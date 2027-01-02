/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
// The DOS services, with the interface of DOS 5 as Ralf Brown's Interrupt List has it: memory, programs, files on drive C
// (disk.h) and the console.

#include "service.h"

#include <stdio.h>
#include <string.h>

enum {
	ROOT_PSP = 0x60, DOS_DATA = 0x70, FIRST_BLOCK = 0xb0,
	LIST = 0x26, CRITICAL_FLAG = 3, IN_DOS = 4, MEDIA = 6, STACK = 0x1f0,
	// The 8088's DOS takes about the room a real one did, and the first program's image goes at 1000h; with memory to go high into it is
	// smaller, and programs packed by EXEPACK, which fail in the first 64 KB, are loaded past them
	FIRST_FREE = 0xfee, FIRST_HIGH_FREE = 0x500, PACKED_FROM = 0xff0,
	SYSTEM = 8,                      // the owner of DOS's own block
	C = 2, D = 3,                    // the drives, from 0
};
enum { DISK_CLUSTERS = 32000 };
enum { FILE_, CON, NUL, AUX, PRN, EMM, CD };  // PcOpen.device
enum {
	E_FUNCTION = 1, E_FILE, E_PATH, E_HANDLES, E_ACCESS, E_HANDLE, E_BLOCKS, E_MEMORY, E_BLOCK, E_ENVIRONMENT, E_FORMAT, E_MODE,
	E_DATA, E_DRIVE = 15, E_CURRENT, E_DEVICE, E_NO_MORE, E_EXISTS = 80,
};

static void fail(struct Pc* pc, uint16_t error) {
	AX = pc->m.dos.error = error;
	setFlag(pc, X86_CF, true);
}
static void done(struct Pc* pc, uint16_t error) {
	if (error) {
		fail(pc, error);
	} else {
		setFlag(pc, X86_CF, false);
	}
}

void pcPrint(struct Pc* pc, const char* text) {
	for (; *text; text++) {
		if (*text == '\n') {
			pcType(pc, '\r');
		}
		pcType(pc, (uint8_t) *text);
	}
}

// --- Memory: blocks one after another, each behind a paragraph with 'M' (or 'Z', the last), its owner and its size

static uint8_t mark(const struct Pc* pc, uint16_t at) { return get8(pc, at, 0); }
static uint16_t owner(const struct Pc* pc, uint16_t at) { return get16(pc, at, 1); }
static uint16_t size(const struct Pc* pc, uint16_t at) { return get16(pc, at, 3); }
static uint16_t memoryEnd(const struct Pc* pc) { return (uint16_t) ((pcHasTandy(pc) ? PC_TANDY_LOW_RAM : PC_LOW_RAM) >> 4); }
static bool isBlock(const struct Pc* pc, uint16_t at) {
	return at < memoryEnd(pc) && (mark(pc, at) == 'M' || mark(pc, at) == 'Z') && at + 1 + size(pc, at) <= memoryEnd(pc);
}
static void block(struct Pc* pc, uint16_t at, uint8_t sign, uint16_t who, uint16_t paragraphs) {
	put8(pc, at, 0, sign);
	put16(pc, at, 1, who);
	put16(pc, at, 3, paragraphs);
}

// A block made this long, with what is over as a free one behind it
static void cut(struct Pc* pc, uint16_t at, uint16_t paragraphs) {
	uint16_t const had = size(pc, at);
	if (had > paragraphs) {
		block(pc, (uint16_t) (at + 1 + paragraphs), mark(pc, at), 0, (uint16_t) (had - paragraphs - 1));
		put8(pc, at, 0, 'M');
		put16(pc, at, 3, paragraphs);
	}
}

static void join(struct Pc* pc, uint16_t at) {
	while (mark(pc, at) == 'M') {
		uint16_t const next = (uint16_t) (at + 1 + size(pc, at));
		if (!isBlock(pc, next) || owner(pc, next)) {
			break;
		}
		put16(pc, at, 3, (uint16_t) (size(pc, at) + 1 + size(pc, next)));
		put8(pc, at, 0, mark(pc, next));
	}
}

static uint16_t allocate(struct Pc* pc, uint16_t paragraphs, uint16_t who, uint16_t* segment, uint16_t* largest) {
	uint16_t best = 0;
	*largest = 0;
	for (uint16_t at = FIRST_BLOCK; ; at = (uint16_t) (at + 1 + size(pc, at))) {
		if (!isBlock(pc, at)) {
			return E_BLOCKS;
		}
		if (!owner(pc, at)) {
			join(pc, at);
			uint16_t const has = size(pc, at);
			*largest = has > *largest ? has : *largest;
			uint8_t const how = pc->m.dos.strategy & 3;
			if (has >= paragraphs && (!best || how == 2 || (how == 1 && has < size(pc, best)))) {
				best = at;
			}
		}
		if (mark(pc, at) == 'Z') {
			break;
		}
	}
	if (!best) {
		return E_MEMORY;
	}
	if ((pc->m.dos.strategy & 3) == 2 && size(pc, best) > paragraphs) {
		uint16_t const at = (uint16_t) (best + size(pc, best) - paragraphs);
		block(pc, at, mark(pc, best), 0, paragraphs);
		block(pc, best, 'M', 0, (uint16_t) (at - best - 1));
		best = at;
	}
	cut(pc, best, paragraphs);
	put16(pc, best, 1, who);
	*segment = (uint16_t) (best + 1);
	return 0;
}

static uint16_t release(struct Pc* pc, uint16_t segment) {
	uint16_t const at = (uint16_t) (segment - 1);
	if (!isBlock(pc, at)) {
		return E_BLOCK;
	}
	put16(pc, at, 1, 0);
	return 0;
}

static uint16_t resize(struct Pc* pc, uint16_t segment, uint16_t paragraphs, uint16_t* largest) {
	uint16_t const at = (uint16_t) (segment - 1);
	if (!isBlock(pc, at)) {
		return E_BLOCK;
	}
	if (paragraphs > size(pc, at)) {
		join(pc, at);
	}
	if (paragraphs > size(pc, at)) {
		*largest = size(pc, at);
		return E_MEMORY;
	}
	cut(pc, at, paragraphs);
	return 0;
}

// --- Names

static char upper(char c) { return c >= 'a' && c <= 'z' ? (char) (c - 32) : c; }

char* pcCurrent(struct Pc* pc, unsigned drive) {
	return drive == C ? pc->m.dos.directory : drive == D && pc->discCount ? pc->m.dos.onCd :
		drive < 2 && pc->m.floppies.disks[drive][0] | pc->m.floppies.folder[drive] ? pc->m.dos.onFloppy[drive] : NULL;
}

void pcFull(const char* path, char out[PC_PATH + 3]) {
	unsigned const drive = pcDriveOf(path);
	snprintf(out, PC_PATH + 3, "%c:%s%s", 'A' + (int) drive, pcIsRoot(path) || drive == C ? "\\" : "", path + (drive == C ? 0 : 2));
}

// On the drive it's said to be on, whatever stands for that
static uint16_t onDrive_(const struct Pc* pc, const char* name, char out[PC_PATH]) {
	unsigned drive = pc->m.dos.drive;
	memset(out, 0, PC_PATH);
	if (name[0] && name[1] == ':') {
		drive = (unsigned) (upper(name[0]) - 'A');
		name += 2;
	}
	// Without floppies drives A and B have the game's files too: an early game moved to a hard disk may still ask for them there
	if (drive < 2 && !pcCurrent((struct Pc*) (uintptr_t) pc, drive)) {
		drive = C;
	}
	const char* const now = pcCurrent((struct Pc*) (uintptr_t) pc, drive);
	if (!now) {
		return E_DRIVE;
	}
	unsigned const root = drive == C ? 0 : 2;
	unsigned at = root;
	memcpy(out, now, root);
	if (*name != '\\' && *name != '/') {
		at = (unsigned) strlen(now);
		memcpy(out, now, at);
	}
	while (*name) {
		unsigned const length = (unsigned) strcspn(name, "\\/");
		if (length == 2 && !memcmp(name, "..", 2)) {
			if (at == root) {
				return E_PATH;
			}
			while (at && out[at - 1] != '\\') {
				out[--at] = 0;
			}
			if (at) {
				out[--at] = 0;
			}
		} else if (length && !(length == 1 && *name == '.')) {
			if (at + 14 > PC_PATH) {
				return E_PATH;
			}
			if (at) {
				out[at++] = '\\';
			}
			unsigned n = 0, dot = 0;
			for (unsigned i = 0; i < length; i++) {
				if (name[i] == '.' && !dot) {
					dot = 1;
					out[at++] = '.';
					n = 0;
				} else if (name[i] == '.') {
					break;
				} else if (n < (dot ? 3 : 8) && (unsigned char) name[i] > ' ') {
					out[at++] = upper(name[i]);
					n++;
				}
			}
			if (at && out[at - 1] == '.') {
				out[--at] = 0;
			}
		}
		name += length + (name[length] != 0);
	}
	// The folder drive C is of can be in its own root by its name
	size_t const top = strlen(pc->top);
	if (top && !strncmp(out, pc->top, top) && (!out[top] || out[top] == '\\')) {
		char first[PC_PATH] = "";
		memcpy(first, out, top);
		if (pcDiskFind(pc, first) < 0) {
			size_t const skip = top + (out[top] != 0);
			memmove(out, out + skip, PC_PATH - skip);
			memset(out + PC_PATH - skip, 0, skip);
		}
	}
	return 0;
}

uint16_t pcWhole(const struct Pc* pc, const char* name, char out[PC_PATH]) {
	uint16_t const error = onDrive_(pc, name, out);
	unsigned const drive = pcDriveOf(out);
	if (error || drive > 1 || !pc->m.floppies.folder[drive]) {
		return error;
	}
	const char* const folder = pc->m.floppies.disks[drive];
	char whole[PC_PATH * 2];
	snprintf(whole, sizeof(whole), "%s%s", folder, *folder ? out + 2 : out[2] ? out + 3 : "");
	memset(out, 0, PC_PATH);
	if (strlen(whole) >= PC_PATH) {
		return E_PATH;
	}
	memcpy(out, whole, strlen(whole));
	return 0;
}

static const char* lastOf(const char* path) {
	const char* const slash = strrchr(path, '\\');
	return slash ? slash + 1 : path;
}

static uint8_t deviceOf(const struct Pc* pc, const char* path) {
	static const struct { char name[9]; uint8_t device; } devices[] = {
		{ "CON", CON }, { "NUL", NUL }, { "AUX", AUX }, { "COM1", AUX }, { "PRN", PRN }, { "LPT1", PRN }, { "EMMXXXX0", EMM },
		{ "MSCD001", CD },
	};
	const char* const name = lastOf(path);
	size_t const length = strcspn(name, ".");
	for (unsigned n = 0; n < sizeof(devices) / sizeof(*devices); n++) {
		if (length == strlen(devices[n].name) && !memcmp(name, devices[n].name, length)) {
			uint8_t const device = devices[n].device;
			return (device != EMM || pcHasEms(pc)) && (device != CD || pc->discCount) ? device : FILE_;
		}
	}
	return FILE_;
}

static bool isDirectory(const struct Pc* pc, const char* path) {
	struct PcInfo info;
	return !*path || (pcIsRoot(path) && (pcOnCd(path) ? pc->m.cd.disc != 0 : pcFat((struct Pc*) (uintptr_t) pc, pcDriveOf(path)) != NULL)) || (pcDiskInfo(pc, pcDiskFind(pc, path), &info) && info.attributes & PC_DIRECTORY);
}

bool pcChangeTo(struct Pc* pc, const char* name) {
	char path[PC_PATH];
	if (pcWhole(pc, name, path) || !isDirectory(pc, path) || onDrive_(pc, name, path)) {
		return false;
	}
	memcpy(pcCurrent(pc, pcDriveOf(path)), path, PC_PATH);
	return true;
}

// Whether what a path is in is there
static bool hasParent(const struct Pc* pc, const char* path) {
	char parent[PC_PATH];
	memcpy(parent, path, PC_PATH);
	char* const slash = strrchr(parent, '\\');
	if (!slash) {
		return true;
	}
	*slash = 0;
	return isDirectory(pc, parent);
}

static uint16_t named(const struct Pc* pc, uint16_t segment, uint16_t offset, char out[PC_PATH]) {
	char name[128] = "";
	for (unsigned n = 0; n < sizeof(name) - 1 && (name[n] = (char) get8(pc, segment, offset + n)); n++) {}
	return name[0] ? pcWhole(pc, name, out) : E_FILE;
}

// "NAME.EXT" to the eleven characters of a directory's entry, with * as question marks
static void spread(const char* name, char out[11]) {
	memset(out, ' ', 11);
	for (unsigned n = 0, end = 8; *name; name++) {
		if (*name == '.' && end == 8) {
			n = 8;
			end = 11;
		} else if (*name == '*') {
			while (n < end) {
				out[n++] = '?';
			}
		} else if (n < end) {
			out[n++] = *name;
		}
	}
}
static bool alike(const char name[11], const char pattern[11]) {
	for (unsigned n = 0; n < 11; n++) {
		if (pattern[n] != '?' && pattern[n] != name[n]) {
			return false;
		}
	}
	return true;
}
bool pcMatches(const char* name, const char* pattern) {
	char a[11], b[11];
	spread(name, a);
	spread(pattern, b);
	return alike(a, b);
}

// --- The date and time

static bool leap(unsigned year) { return year % 4 == 0 && (year % 100 || year % 400 == 0); }
static unsigned monthDays(unsigned year, unsigned month) {
	static uint8_t const days[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
	return days[month - 1] + (month == 2 && leap(year));
}

static void date(struct Pc* pc, unsigned* year, unsigned* month, unsigned* day) {
	struct PcDos* const d = &pc->m.dos;
	if (bda8(pc, 0x70)) {
		setBda8(pc, 0x70, 0);
		d->days++;
	}
	unsigned left = d->days;
	for (*year = 1980; left >= 365u + leap(*year); (*year)++) {
		left -= 365u + leap(*year);
	}
	for (*month = 1; left >= monthDays(*year, *month); (*month)++) {
		left -= monthDays(*year, *month);
	}
	*day = left + 1;
}

// In hundredths: the timer's ticks are 65536 of its 1193182 clocks a second
static uint32_t hundredths(const struct Pc* pc) {
	uint64_t const ticks = bda16(pc, 0x6c) | (uint32_t) bda16(pc, 0x6e) << 16;
	uint32_t const time = (uint32_t) (ticks * 6553600 / 1193182);
	return time < 8640000 ? time : 8639999;
}

static void stamp(struct Pc* pc, uint16_t* onDate, uint16_t* onTime) {
	unsigned year, month, day;
	date(pc, &year, &month, &day);
	uint32_t const seconds = hundredths(pc) / 100;
	*onDate = (uint16_t) ((year - 1980) << 9 | month << 5 | day);
	*onTime = (uint16_t) (seconds / 3600 << 11 | seconds / 60 % 60 << 5 | seconds % 60 / 2);
}

// --- Open files: a program's handles, in its prefix, are numbers of these

static uint32_t handleAt(const struct Pc* pc, uint16_t handle) {
	uint16_t const psp = pc->m.dos.psp;
	return handle < get16(pc, psp, 0x32) ? pcAt(pc, get16(pc, psp, 0x36), get16(pc, psp, 0x34) + (uint32_t) handle) : 0;
}

static struct PcOpen* opened(struct Pc* pc, uint16_t handle) {
	uint32_t const at = handleAt(pc, handle);
	uint8_t const n = at ? pcRead8(pc, at) : 0xff;
	return n < PC_OPEN_FILES && pc->m.dos.open[n].uses ? &pc->m.dos.open[n] : NULL;
}

static uint16_t openNew(struct Pc* pc, int file, uint8_t device, uint8_t mode, uint16_t* handle) {
	struct PcDos* const d = &pc->m.dos;
	uint16_t h = 0;
	while (handleAt(pc, h) && pcRead8(pc, handleAt(pc, h)) != 0xff) {
		h++;
	}
	unsigned n = 0;
	while (n < PC_OPEN_FILES && d->open[n].uses) {
		n++;
	}
	if (!handleAt(pc, h) || n == PC_OPEN_FILES) {
		return E_HANDLES;
	}
	d->open[n] = (struct PcOpen) { .file = file, .uses = 1, .mode = mode & 3, .device = device };
	pcWrite8(pc, handleAt(pc, h), (uint8_t) n);
	*handle = h;
	return 0;
}

static uint16_t closeHandle(struct Pc* pc, uint16_t handle) {
	struct PcOpen* const o = opened(pc, handle);
	if (!o) {
		return E_HANDLE;
	}
	struct PcInfo info;
	if (!--o->uses && o->written && !o->device && pcDiskIsOurs(o->file) && pcDiskInfo(pc, o->file, &info)) {
		uint16_t onDate, onTime;
		stamp(pc, &onDate, &onTime);
		pcDiskStamp(pc, o->file, onDate, onTime, info.attributes | 0x20);
	}
	pcWrite8(pc, handleAt(pc, handle), 0xff);
	return 0;
}

// A file about to be changed; everything that has it open follows it to its new number
static int changing(struct Pc* pc, int file) {
	int const now = pcDiskChange(pc, file);
	for (unsigned n = 0; n < PC_OPEN_FILES && now >= 0; n++) {
		struct PcOpen* const o = &pc->m.dos.open[n];
		o->file = o->uses && !o->device && o->file == file ? now : o->file;
	}
	return now;
}

static uint16_t openPath(struct Pc* pc, const char* path, uint8_t mode, uint16_t* handle) {
	uint8_t const device = deviceOf(pc, path);
	if (device) {
		return openNew(pc, -1, device, 2, handle);
	}
	struct PcInfo info;
	int const file = pcDiskFind(pc, path);
	if (!pcDiskInfo(pc, file, &info)) {
		return hasParent(pc, path) ? E_FILE : E_PATH;
	}
	// (Programs open what's on a CD to be written too, and only read it)
	if (info.attributes & (PC_DIRECTORY | ((mode & 3) == 1 || (mode & 3 && !pcOnCd(path)) ? 1 : 0))) {
		return E_ACCESS;
	}
	return (mode & 3) == 3 ? E_MODE : openNew(pc, file, FILE_, mode, handle);
}

// An empty file of this name, in place of any that was there
static uint16_t makePath(struct Pc* pc, const char* path, uint8_t attributes, int* made) {
	struct PcInfo info;
	uint16_t onDate, onTime;
	int file = pcDiskFind(pc, path);
	stamp(pc, &onDate, &onTime);
	if (!hasParent(pc, path)) {
		return E_PATH;
	}
	if (pcIsRoot(path) || strpbrk(path, "*?")) {
		return E_ACCESS;
	}
	if (pcDiskInfo(pc, file, &info)) {
		if (info.attributes & (PC_DIRECTORY | 1)) {
			return E_ACCESS;
		}
		file = changing(pc, file);
		if (file < 0) {
			return E_ACCESS;
		}
		pcDiskResize(pc, file, 0);
		pcDiskStamp(pc, file, onDate, onTime, (attributes & 0x27) | 0x20);
	} else {
		file = pcDiskMake(pc, path, (attributes & 0x27) | 0x20, onDate, onTime);
	}
	*made = file;
	return file < 0 ? E_ACCESS : 0;
}

static uint16_t createPath(struct Pc* pc, const char* path, uint8_t attributes, uint16_t* handle) {
	uint8_t const device = deviceOf(pc, path);
	int file;
	uint16_t const error = device ? 0 : makePath(pc, path, attributes, &file);
	return error ? error : openNew(pc, device ? -1 : file, device, 2, handle);
}

static uint8_t buffer[0x10000];

static uint32_t readTo(struct Pc* pc, int file, uint32_t at, uint16_t segment, uint16_t offset, uint32_t count) {
	count = pcDiskRead(pc, file, at, buffer, count);
	for (uint32_t n = 0; n < count; n++) {
		put8(pc, segment, offset + n, buffer[n]);
	}
	return count;
}
static uint32_t writeFrom(struct Pc* pc, int file, uint32_t at, uint16_t segment, uint16_t offset, uint32_t count) {
	for (uint32_t n = 0; n < count; n++) {
		buffer[n] = get8(pc, segment, offset + n);
	}
	return pcDiskWrite(pc, file, at, buffer, count);
}

// --- The console

static void typeOut(struct Pc* pc, uint8_t character) {
	if (character == 9) {
		do {
			pcConsole(pc, ' ');
		} while (bda8(pc, 0x50 + (bda8(pc, 0x62) & 7) * 2u) & 7);
	} else {
		pcConsole(pc, character);
	}
}

// The next character typed, or -1; an extended key is a 0 and then its code
static int typedIn(struct Pc* pc) {
	struct PcDos* const d = &pc->m.dos;
	uint16_t key;
	if (d->second) {
		uint8_t const second = d->second;
		d->second = 0;
		return second;
	}
	if (!pcKeyWaiting(pc, &key)) {
		return -1;
	}
	pcKeyTaken(pc);
	d->second = key & 0xff ? 0 : (uint8_t) (key >> 8);
	return key & 0xff;
}
static bool typedAny(const struct Pc* pc) {
	uint16_t key;
	return pc->m.dos.second || pcKeyWaiting(pc, &key);
}

static void terminate(struct Pc* pc, uint8_t code, uint8_t how, uint16_t stay);

int pcReadLine(struct Pc* pc, unsigned most) {
	struct PcDos* const d = &pc->m.dos;
	if (!d->reading) {
		d->reading = 1;
		d->typed = 0;
	}
	most = most < PC_LINE - 1 ? most : PC_LINE - 1;
	for (int c; (c = typedIn(pc)) >= 0; ) {
		if (c == 13) {
			d->line[d->typed] = 0;
			d->reading = 0;
			return 1;
		}
		if (c == 3) {
			pcPrint(pc, "^C\n");
			d->reading = 0;
			terminate(pc, 0, 1, 0);
			return -1;
		}
		if (c == 8 && d->typed) {
			d->typed--;
			pcPrint(pc, "\b \b");
		} else if (c == 0) {
			typedIn(pc);
		} else if (c >= ' ' && d->typed < most) {
			d->line[d->typed++] = (char) c;
			pcType(pc, (uint8_t) c);
		}
	}
	return 0;
}

// --- Programs

static void farPut(struct Pc* pc, uint16_t segment, uint32_t offset, uint16_t toSegment, uint16_t toOffset) {
	put16(pc, segment, offset, toOffset);
	put16(pc, segment, offset + 2, toSegment);
}
static void farCopy(struct Pc* pc, uint16_t segment, uint32_t offset, uint16_t from, uint32_t at) {
	farPut(pc, segment, offset, get16(pc, from, at + 2), get16(pc, from, at));
}

static void prefix(struct Pc* pc, uint16_t psp, uint16_t end, uint16_t parent, uint16_t environment) {
	for (unsigned n = 0; n < 0x100; n++) {
		put8(pc, psp, n, 0);
	}
	put16(pc, psp, 0x00, 0x20cd);
	put16(pc, psp, 0x02, end);
	farCopy(pc, psp, 0x0a, 0, 0x22 * 4);
	farCopy(pc, psp, 0x0e, 0, 0x23 * 4);
	farCopy(pc, psp, 0x12, 0, 0x24 * 4);
	put16(pc, psp, 0x16, parent);
	for (unsigned n = 0; n < 20; n++) {
		put8(pc, psp, 0x18 + n, 0xff);
	}
	put16(pc, psp, 0x2c, environment);
	put16(pc, psp, 0x32, 20);
	farPut(pc, psp, 0x34, psp, 0x18);
	farPut(pc, psp, 0x38, 0xffff, 0xffff);
	put16(pc, psp, 0x40, 5);
	put16(pc, psp, 0x50, 0x21cd);    // int 21h; retf
	put8(pc, psp, 0x52, 0xcb);
	for (unsigned n = 0; n < 11; n++) {
		put8(pc, psp, 0x5d + n, ' ');
		put8(pc, psp, 0x6d + n, ' ');
	}
	put8(pc, psp, 0x81, 13);
}

struct Program { uint16_t psp, cs, ip, ss, sp; };
struct Header { uint16_t sign, last, pages, relocations, paragraphs, least, most, ss, sp, sum, ip, cs, table, overlay; };

// The image into memory from a segment on, its addresses moved by another
static bool image(struct Pc* pc, int file, const struct Header* h, uint32_t bytes, uint16_t segment, uint16_t factor) {
	uint32_t const from = h ? h->paragraphs * 16u : 0;
	for (uint32_t at = 0, some; at < bytes; at += some) {
		some = bytes - at < 0x8000 ? bytes - at : 0x8000;
		if (readTo(pc, file, from + at, (uint16_t) (segment + (at >> 4)), 0, some) < some) {
			break;                   // (a file shorter than its header says is loaded as far as it goes)
		}
	}
	for (unsigned n = 0; h && n < h->relocations; n++) {
		uint16_t where[2];
		if (pcDiskRead(pc, file, h->table + n * 4u, where, 4) < 4) {
			return false;
		}
		uint16_t const at = (uint16_t) (segment + where[1]);
		put16(pc, at, where[0], (uint16_t) (get16(pc, at, where[0]) + factor));
	}
	return true;
}

static bool header(struct Pc* pc, int file, struct Header* h) {
	return pcDiskRead(pc, file, 0, h, sizeof(*h)) == sizeof(*h) && (h->sign == 0x5a4d || h->sign == 0x4d5a);
}
static uint32_t imageSize(const struct Header* h) {
	uint32_t const all = h->pages * 512u - (h->last & 511 ? 512 - (h->last & 511) : 0), before = h->paragraphs * 16u;
	return all > before ? all - before : 0;
}

// Packed by EXEPACK, whose mark is before its first instruction
static bool isPacked(struct Pc* pc, int file, const struct Header* h) {
	uint8_t two[2];
	uint32_t const at = h->paragraphs * 16u + ((((uint32_t) h->cs << 4) + h->ip - 2) & 0xfffff);
	return pcDiskRead(pc, file, at, two, 2) == 2 && two[0] == 'R' && two[1] == 'B';
}
enum { BELOW = 5 };                  // where such a block has the program it is for
// Takes what is free below a segment, but for the last of it, so that the next block is past it; how many it took
static unsigned fillBelow(struct Pc* pc, uint16_t segment, uint16_t* taken, unsigned most) {
	unsigned count = 0;
	for (uint16_t at = FIRST_BLOCK; isBlock(pc, at) && at + 1 < segment && count < most; at = (uint16_t) (at + 1 + size(pc, at))) {
		if (!owner(pc, at)) {
			join(pc, at);
			cut(pc, at, (uint16_t) (size(pc, at) < segment - at - 2 ? size(pc, at) : segment - at - 2));
			put16(pc, at, 1, SYSTEM);
			taken[count++] = (uint16_t) (at + 1);
		}
		if (mark(pc, at) == 'Z') {
			break;
		}
	}
	return count;
}

static uint16_t load(struct Pc* pc, int file, const char* path, uint16_t environment, struct Program* p) {
	struct PcDos* const d = &pc->m.dos;
	struct PcInfo info;
	struct Header h;
	if (!pcDiskInfo(pc, file, &info)) {
		return E_FILE;
	}
	bool const exe = header(pc, file, &h);
	uint32_t const bytes = exe ? imageSize(&h) : info.size;
	if (!exe && bytes > 0xff00) {
		return E_MEMORY;
	}
	// Its environment: a copy, and the program's own name behind it
	environment = environment ? environment : get16(pc, d->psp, 0x2c);
	unsigned length = 0;
	while (environment && length < 0x7f00 && (get8(pc, environment, length) || get8(pc, environment, length + 1))) {
		length++;
	}
	length += length ? 1 : 0;        // (its last variable's 0)
	uint16_t copy, largest;
	uint16_t error = allocate(pc, (uint16_t) ((length + 2 + 2 + 3 + PC_PATH + 15) / 16), SYSTEM, &copy, &largest);
	if (error) {
		return error;
	}
	for (unsigned n = 0; n < length; n++) {
		put8(pc, copy, n, get8(pc, environment, n));
	}
	unsigned at = length;
	put8(pc, copy, at++, 0);
	if (!length) {
		put8(pc, copy, at++, 0);
	}
	put16(pc, copy, at, 1);
	at += 2;
	char full[PC_PATH + 3];
	pcFull(path, full);
	for (const char* s = full; ; s++) {
		put8(pc, copy, at++, (uint8_t) *s);
		if (!*s) {
			break;
		}
	}
	// Its memory: as much as it asks for, if it has to do with less
	// (DOS goes by whole pages, however full the last one is, and some programs count on what is over)
	uint32_t const paged = exe && h.pages * 32u > h.paragraphs ? h.pages * 32u - h.paragraphs : (bytes + 15) / 16;
	uint32_t const fixed = 0x10 + (paged > (bytes + 15) / 16 ? paged : (bytes + 15) / 16);
	uint32_t const least = fixed + (exe ? h.least : 0x10), most = exe && (h.least || h.most) ? fixed + h.most : 0xffff;
	uint16_t psp;
	uint16_t taken[16];
	unsigned const filled = exe && isPacked(pc, file, &h) ? fillBelow(pc, PACKED_FROM, taken, 16) : 0;
	allocate(pc, 0xffff, SYSTEM, &psp, &largest);
	// (Some programs' most is below their least, which they still need)
	uint32_t const wanted = most > least ? most : least;
	uint16_t const paragraphs = wanted < largest ? (uint16_t) wanted : largest;
	error = largest < least ? E_MEMORY : allocate(pc, paragraphs, SYSTEM, &psp, &largest);
	if (error) {
		for (unsigned n = 0; n < filled; n++) {
			release(pc, taken[n]);
		}
		release(pc, copy);
		return error;
	}
	// (What is below it stays taken until it ends, as with DOS's own LOADFIX: a block from there couldn't grow, as some programs have theirs do.
	// It isn't the program's, as some give back all that is. The block says whose end it waits for)
	for (unsigned n = 0; n < filled; n++) {
		put16(pc, (uint16_t) (taken[n] - 1), BELOW, psp);
	}
	put16(pc, (uint16_t) (copy - 1), 1, psp);
	put16(pc, (uint16_t) (psp - 1), 1, psp);
	const char* const name = lastOf(path);
	for (unsigned n = 0, end = 0; n < 8; n++) {
		end = end || !name[n] || name[n] == '.';
		put8(pc, (uint16_t) (psp - 1), 8 + n, end ? 0 : (uint8_t) name[n]);
	}
	prefix(pc, psp, (uint16_t) (psp + paragraphs), d->psp, copy);
	for (uint16_t n = 0; n < 20; n++) {
		struct PcOpen* const o = opened(pc, n);
		if (o) {
			o->uses++;
			put8(pc, psp, 0x18u + n, pcRead8(pc, handleAt(pc, n)));
		}
	}
	// (With neither a least nor a most, at the top of its memory)
	uint16_t const start = exe && !h.least && !h.most ? (uint16_t) (psp + paragraphs - (bytes + 15) / 16) : (uint16_t) (psp + 0x10);
	*p = (struct Program) { psp, psp, 0x100, psp, (uint16_t) (paragraphs < 0x1000 ? paragraphs * 16 - 2 : 0xfffe) };
	if (!image(pc, file, exe ? &h : NULL, bytes, start, start)) {
		error = E_FORMAT;
	}
	if (exe) {
		*p = (struct Program) { psp, (uint16_t) (start + h.cs), h.ip, (uint16_t) (start + h.ss), h.sp };
	} else {
		put16(pc, psp, p->sp, 0);
	}
	return error;
}

static void begin(struct Pc* pc, const struct Program* p) {
	setSegment(pc, X86_SS, p->ss);
	SP = p->sp;
	setSegment(pc, X86_DS, p->psp);
	setSegment(pc, X86_ES, p->psp);
	AX = BX = 0;
	CX = 0xff;
	DX = p->psp;
	SI = p->ip;
	DI = p->sp;
	BP = 0x91c;
	push16(pc, X86_IF | 0xf002);
	push16(pc, p->cs);
	push16(pc, p->ip);
	pc->m.dos.dta = (uint32_t) p->psp << 16 | 0x80;
}

// Loaded, with the parent's registers put on its stack for when the program ends
// (Its path is behind its environment's two zeros and a count)
bool pcSettingUp(const struct Pc* pc) {
	uint16_t const environment = pc->m.dos.psp ? get16(pc, pc->m.dos.psp, 0x2c) : 0;
	uint32_t at = 0;
	while (environment && at < 0x7f00 && (get8(pc, environment, at) || get8(pc, environment, at + 1))) {
		at++;
	}
	char path[PC_PATH] = "";
	for (unsigned n = 0; environment && at < 0x7f00 && n < PC_PATH - 1 && (path[n] = (char) get8(pc, environment, at + 4 + n)); n++) {}
	return pcDiskSetsUp(path);
}

static uint16_t spawn(struct Pc* pc, const char* path, uint16_t environment, struct Program* p) {
	struct PcInfo info;
	int const file = pcDiskFind(pc, path);
	if (!pcDiskInfo(pc, file, &info)) {
		return hasParent(pc, path) ? E_FILE : E_PATH;
	}
	if (info.attributes & PC_DIRECTORY) {
		return E_ACCESS;
	}
	farCopy(pc, 0, 0x22 * 4, SEG(X86_SS), SP);
	uint16_t const error = load(pc, file, path, environment, p);
	if (error) {
		return error;
	}
	setFlag(pc, X86_CF, false);
	uint16_t const kept[] = { SEG(X86_ES), SEG(X86_DS), BP, DI, SI, DX, CX, BX, AX };
	for (unsigned n = 0; n < 9; n++) {
		push16(pc, kept[n]);
	}
	farPut(pc, pc->m.dos.psp, 0x2e, SEG(X86_SS), SP);
	pc->m.dos.psp = p->psp;
	return 0;
}

static void terminate(struct Pc* pc, uint8_t code, uint8_t how, uint16_t stay) {
	struct PcDos* const d = &pc->m.dos;
	uint16_t const psp = d->psp, parent = get16(pc, psp, 0x16);
	d->exit = (uint16_t) (how << 8 | code);
	d->reading = d->second = 0;
	if (psp == ROOT_PSP) {
		pcShell(pc);
		return;
	}
	if (how != 3) {
		uint16_t const handles = get16(pc, psp, 0x32);
		for (uint16_t n = 0; n < handles; n++) {
			closeHandle(pc, n);
		}
		for (uint16_t at = FIRST_BLOCK; isBlock(pc, at); at = (uint16_t) (at + 1 + size(pc, at))) {
			if (owner(pc, at) == psp || (owner(pc, at) == SYSTEM && get16(pc, at, BELOW) == psp)) {
				put16(pc, at, BELOW, 0);
				put16(pc, at, 1, 0);
			}
			if (mark(pc, at) == 'Z') {
				break;
			}
		}
	} else {
		uint16_t largest;
		resize(pc, psp, stay, &largest);
	}
	for (unsigned n = 0; n < 3; n++) {
		farCopy(pc, 0, (0x22 + n) * 4, psp, 0x0a + n * 4);
	}
	d->psp = parent;
	setSegment(pc, X86_SS, get16(pc, parent, 0x30));
	SP = get16(pc, parent, 0x2e);
	AX = pop16(pc);
	BX = pop16(pc);
	CX = pop16(pc);
	DX = pop16(pc);
	SI = pop16(pc);
	DI = pop16(pc);
	BP = pop16(pc);
	setSegment(pc, X86_DS, pop16(pc));
	setSegment(pc, X86_ES, pop16(pc));
	farCopy(pc, SEG(X86_SS), SP, psp, 0x0a);
}

// A name in a command's arguments into a file control block; how far it got
static unsigned toFcb(struct Pc* pc, uint16_t segment, unsigned from, uint16_t toSegment, unsigned to, uint8_t options, uint8_t* result) {
	static char const stops[] = ":.;,=+\t \"/\\[]<>|";
	unsigned at = from;
	*result = 0;
	while (get8(pc, segment, at) == ' ' || get8(pc, segment, at) == 9 ||
			(options & 1 && get8(pc, segment, at) && strchr(":.;,=+", get8(pc, segment, at)))) {
		at++;
	}
	uint8_t drive = 0;
	if (get8(pc, segment, at + 1) == ':') {
		drive = (uint8_t) (upper((char) get8(pc, segment, at)) - 'A' + 1);
		*result = drive == C + 1 ? 0 : 0xff;
		at += 2;
	}
	if (drive || !(options & 2)) {
		put8(pc, toSegment, to, drive);
	}
	for (unsigned part = 0; part < 2; part++) {
		unsigned const first = part ? 9 : 1, room = part ? 3 : 8;
		unsigned n = 0;
		if (part) {
			if (get8(pc, segment, at) != '.') {
				if (!(options & 8)) {
					for (; n < room; n++) {
						put8(pc, toSegment, to + first + n, ' ');
					}
				}
				break;
			}
			at++;
		}
		char filler = ' ';
		for (uint8_t c; (c = get8(pc, segment, at)) > ' ' && !strchr(stops, c); at++) {
			if (c == '*') {
				filler = '?';
				for (; n < room; n++) {
					put8(pc, toSegment, to + first + n, '?');
				}
			} else if (n < room) {
				filler = c == '?' ? '?' : filler;
				put8(pc, toSegment, to + first + n++, (uint8_t) upper((char) c));
			}
		}
		*result = filler == '?' && *result != 0xff ? 1 : *result;
		if (n || part || !(options & 4)) {
			for (; n < room; n++) {
				put8(pc, toSegment, to + first + n, ' ');
			}
		}
	}
	return at;
}

uint16_t pcExecute(struct Pc* pc, const char* path, const char* tail) {
	struct Program p;
	uint16_t const error = spawn(pc, path, 0, &p);
	if (error) {
		return error;
	}
	unsigned length = (unsigned) strlen(tail);
	length = length < 126 ? length : 126;
	put8(pc, p.psp, 0x80, (uint8_t) length);
	for (unsigned n = 0; n < length; n++) {
		put8(pc, p.psp, 0x81 + n, (uint8_t) tail[n]);
	}
	put8(pc, p.psp, 0x81 + length, 13);
	uint8_t result;
	unsigned const next = toFcb(pc, p.psp, 0x81, p.psp, 0x5c, 1, &result);
	toFcb(pc, p.psp, next, p.psp, 0x6c, 1, &result);
	begin(pc, &p);
	return 0;
}

static void execute(struct Pc* pc) {
	uint16_t const es = SEG(X86_ES), bx = BX;
	uint8_t const how = AL;
	char path[PC_PATH];
	uint16_t error = named(pc, SEG(X86_DS), DX, path);
	if (error || (how != 0 && how != 1 && how != 3)) {
		fail(pc, error ? error : E_FUNCTION);
		return;
	}
	if (how == 3) {
		int const file = pcDiskFind(pc, path);
		struct PcInfo info;
		struct Header h;
		if (!pcDiskInfo(pc, file, &info)) {
			fail(pc, E_FILE);
			return;
		}
		bool const exe = header(pc, file, &h);
		done(pc, image(pc, file, exe ? &h : NULL, exe ? imageSize(&h) : info.size, get16(pc, es, bx), get16(pc, es, bx + 2u)) ? 0 : E_FORMAT);
		return;
	}
	uint16_t const tail = get16(pc, es, bx + 2u), tailAt = get16(pc, es, bx + 4u);
	if (!strcmp(lastOf(path), "COMMAND.COM") && pcDiskFind(pc, path) < 0 && !how) {
		char line[PC_LINE] = "";
		unsigned length = get8(pc, tailAt, tail), n = 0;
		length = length < PC_LINE - 1 ? length : PC_LINE - 1;
		while (n < length && (line[n] = (char) get8(pc, tailAt, tail + 1u + n)) != 13) {
			n++;
		}
		line[n] = 0;
		const char* const command = strstr(line, "/C") ? strstr(line, "/C") : strstr(line, "/c");
		int const result = command ? pcShellCommand(pc, command + 2) : 1;
		if (result) {
			pc->m.dos.exit = 0;
			setFlag(pc, X86_CF, false);
		}
		return;
	}
	struct Program p;
	error = spawn(pc, path, get16(pc, es, bx), &p);
	if (error) {
		fail(pc, error);
		return;
	}
	uint8_t const length = get8(pc, tailAt, tail);
	for (unsigned n = 0; n < 128 && n < length + 2u; n++) {
		put8(pc, p.psp, 0x80 + n, get8(pc, tailAt, tail + n));
	}
	for (unsigned n = 0; n < 2; n++) {
		uint16_t const at = get16(pc, es, bx + 6u + n * 4), segment = get16(pc, es, bx + 8u + n * 4);
		for (unsigned i = 0; i < 12 && (at != 0xffff || segment != 0xffff); i++) {
			put8(pc, p.psp, 0x5c + n * 16 + i, get8(pc, segment, at + i));
		}
	}
	if (!how) {
		begin(pc, &p);
		return;
	}
	// Only loaded: the caller goes on, and is to start it
	AX = pop16(pc);
	SP = (uint16_t) (SP + 16);
	p.sp = (uint16_t) (p.sp - 2);
	put16(pc, p.ss, p.sp, 0);
	farPut(pc, es, bx + 0x0eu, p.ss, p.sp);
	farPut(pc, es, bx + 0x12u, p.cs, p.ip);
	pc->m.dos.dta = (uint32_t) p.psp << 16 | 0x80;
}

// --- Looking through a directory

// The next entry from a number on that fits: 0 and 1 are "." and "..", the files follow; 0xffff the disk's name.
// The number after it, or 0 for none
static uint32_t look(struct Pc* pc, const char* directory, const char pattern[11], uint8_t attributes, uint32_t from,
		struct PcInfo* info, char name[13]) {
	if (attributes == 8) {
		memcpy(name, "ARQDOS", 7);
		if (pcOnCd(directory)) {
			pcCdLabel(pc, name);
			from = from || !name[0];
		} else if (pcDriveOf(directory) < 2) {
			struct PcFat const* const f = pcFat(pc, pcDriveOf(directory));
			memcpy(name, f ? f->label : "", f ? sizeof(f->label) : 1);
			from = from || !name[0];
		}
		*info = (struct PcInfo) { name, 0, 0, 0, 8 };   // (the name has no date)
		return from ? 0 : 0xffff;
	}
	size_t const length = strlen(directory);
	int const first = pcDiskFirst(directory);
	uint32_t const count = (uint32_t) (pcDiskEnd(pc, directory) - first) + 2;
	for (uint32_t n = from; n < count; n++) {
		if (n < 2) {
			if (pcIsRoot(directory)) {
				continue;
			}
			memcpy(name, "..", 3);
			name[n + 1] = 0;
			*info = (struct PcInfo) { name, 0, PC_DISK_DATE, 0, PC_DIRECTORY };
			char dots[11];
			memset(dots, ' ', 11);
			memcpy(dots, name, n + 1);
			if (!alike(dots, pattern)) {
				continue;
			}
		} else {
			if (!pcDiskInfo(pc, first + (int) n - 2, info) || strncmp(info->path, directory, length) || (length && info->path[length] != '\\')) {
				continue;
			}
			const char* const rest = info->path + length + (length != 0);
			char spreadOut[11];
			if (strchr(rest, '\\') || strlen(rest) > 12) {
				continue;
			}
			spread(rest, spreadOut);
			if (!alike(spreadOut, pattern)) {
				continue;
			}
			memcpy(name, rest, strlen(rest) + 1);
		}
		if (!(info->attributes & ~attributes & 0x16)) {
			return n + 1;
		}
	}
	return 0;
}

static void directoryOf(char* path) {
	char* const slash = strrchr(path, '\\');
	*(slash ? slash : path + (pcDriveOf(path) == C ? 0 : 2)) = 0;
}

static void findNext(struct Pc* pc) {
	uint16_t const segment = (uint16_t) (pc->m.dos.dta >> 16), at = (uint16_t) pc->m.dos.dta;
	char directory[PC_PATH] = "", pattern[11], name[13];
	struct PcInfo info;
	uint16_t const in = get16(pc, segment, at + 0x0fu);
	unsigned const drive = (get8(pc, segment, at) - 1u) & 3;
	if (drive != C) {
		directory[0] = (char) ('A' + drive);
		directory[1] = ':';
	}
	if (in && pcDiskInfo(pc, pcDiskFirst(directory) + in - 1, &info)) {
		memcpy(directory, info.path, PC_PATH);
	}
	for (unsigned n = 0; n < 11; n++) {
		pattern[n] = (char) get8(pc, segment, at + 1u + n);
	}
	uint32_t const next = look(pc, directory, pattern, get8(pc, segment, at + 0x0cu), get16(pc, segment, at + 0x0du), &info, name);
	if (!next) {
		fail(pc, E_NO_MORE);
		return;
	}
	put16(pc, segment, at + 0x0du, (uint16_t) next);
	put8(pc, segment, at + 0x15u, info.attributes);
	put16(pc, segment, at + 0x16u, info.time);
	put16(pc, segment, at + 0x18u, info.date);
	put16(pc, segment, at + 0x1au, (uint16_t) info.size);
	put16(pc, segment, at + 0x1cu, (uint16_t) (info.size >> 16));
	for (unsigned n = 0; n < 13; n++) {
		put8(pc, segment, at + 0x1eu + n, n <= strlen(name) ? (uint8_t) name[n] : 0);
	}
	AX = 0;
	done(pc, 0);
}

static void findFirst(struct Pc* pc) {
	uint16_t const segment = (uint16_t) (pc->m.dos.dta >> 16), at = (uint16_t) pc->m.dos.dta;
	char path[PC_PATH], pattern[11];
	uint16_t const error = named(pc, SEG(X86_DS), DX, path);
	if (error) {
		fail(pc, error);
		return;
	}
	spread(lastOf(path), pattern);
	directoryOf(path);
	if (!isDirectory(pc, path)) {
		fail(pc, E_PATH);
		return;
	}
	put8(pc, segment, at, (uint8_t) (pcDriveOf(path) + 1));
	for (unsigned n = 0; n < 11; n++) {
		put8(pc, segment, at + 1u + n, (uint8_t) pattern[n]);
	}
	put8(pc, segment, at + 0x0cu, CL & 0x3f);
	put16(pc, segment, at + 0x0du, 0);
	put16(pc, segment, at + 0x0fu, !pcIsRoot(path) ? (uint16_t) (pcDiskFind(pc, path) - pcDiskFirst(path) + 1) : 0);
	findNext(pc);
}

// --- File control blocks, DOS 1's way to files: the program keeps the block, and a file is its name in the current directory

static void fcbName(const struct Pc* pc, unsigned at, char out[13]) {
	unsigned n = 0;
	for (unsigned i = 0; i < 11; i++) {
		uint8_t const c = get8(pc, SEG(X86_DS), at + 1 + i);
		if (i == 8 && c != ' ') {
			out[n++] = '.';
		}
		if (c > ' ') {
			out[n++] = upper((char) c);
		}
	}
	out[n] = 0;
}

static uint32_t get32(const struct Pc* pc, unsigned at) {
	return get16(pc, SEG(X86_DS), at) | (uint32_t) get16(pc, SEG(X86_DS), at + 2) << 16;
}

static void fcbOpened(struct Pc* pc, unsigned at, const struct PcInfo* info) {
	uint16_t const ds = SEG(X86_DS);
	put8(pc, ds, at, get8(pc, ds, at) ? get8(pc, ds, at) : (uint8_t) (pc->m.dos.drive + 1));
	put16(pc, ds, at + 0x0c, 0);
	put16(pc, ds, at + 0x0e, 128);
	put16(pc, ds, at + 0x10, (uint16_t) info->size);
	put16(pc, ds, at + 0x12, (uint16_t) (info->size >> 16));
	put16(pc, ds, at + 0x14, info->date);
	put16(pc, ds, at + 0x16, info->time);
}

// Records between the file and the transfer area: 0, 1 the end was reached (2: no room), 3 a part of the last
static uint8_t fcbRecords(struct Pc* pc, int file, unsigned at, uint32_t record, uint16_t* count, bool write) {
	uint16_t const ds = SEG(X86_DS), wide = get16(pc, ds, at + 0x0e) ? get16(pc, ds, at + 0x0e) : 128;
	uint16_t const segment = (uint16_t) (pc->m.dos.dta >> 16), to = (uint16_t) pc->m.dos.dta;
	uint32_t bytes = (uint32_t) *count * wide;
	uint32_t const from = record * wide;
	bytes = bytes > 0xffffu - to ? 0xffffu - to : bytes;
	if (write) {
		file = changing(pc, file);
		if (file < 0) {
			*count = 0;
			return 1;
		}
		if (!*count) {
			pcDiskResize(pc, file, from);
		}
		uint32_t const wrote = writeFrom(pc, file, from, segment, to, bytes);
		struct PcInfo info;
		pcDiskInfo(pc, file, &info);
		put16(pc, ds, at + 0x10, (uint16_t) info.size);
		put16(pc, ds, at + 0x12, (uint16_t) (info.size >> 16));
		*count = (uint16_t) (wrote / wide);
		return wrote < bytes;
	}
	uint32_t const got = readTo(pc, file, from, segment, to, bytes);
	uint32_t const whole = (got + wide - 1) / wide;
	for (uint32_t n = got; n < whole * wide; n++) {
		put8(pc, segment, to + n, 0);
	}
	bool const all = whole == *count;
	*count = (uint16_t) whole;
	return got % wide ? 3 : all ? 0 : 1;
}

static void fcbFind(struct Pc* pc, unsigned at, uint8_t attributes, uint32_t from) {
	uint16_t segment = (uint16_t) (pc->m.dos.dta >> 16), to = (uint16_t) pc->m.dos.dta;
	char pattern[11], name[13], out[11];
	struct PcInfo info;
	for (unsigned n = 0; n < 11; n++) {
		pattern[n] = upper((char) get8(pc, SEG(X86_DS), at + 1 + n));
	}
	uint8_t const given = get8(pc, SEG(X86_DS), at), drive = given ? (uint8_t) (given - 1) : pc->m.dos.drive;
	char const here[] = { (char) ('A' + (drive & 31)), ':', '.', 0 };
	char directory[PC_PATH];
	uint32_t const next = !pcWhole(pc, here, directory) ? look(pc, directory, pattern, attributes, from, &info, name) : 0;
	if (!next) {
		AL = 0xff;
		return;
	}
	put16(pc, SEG(X86_DS), at + 0x0c, (uint16_t) next);
	if (get8(pc, SEG(X86_DS), DX) == 0xff) {
		put8(pc, segment, to, 0xff);
		put8(pc, segment, to + 6u, attributes);
		to = (uint16_t) (to + 7);
	}
	for (unsigned n = 0; n < 33; n++) {
		put8(pc, segment, to + n, 0);
	}
	spread(name, out);
	if (name[0] == '.') {
		memset(out, ' ', 11);
		memcpy(out, name, strlen(name));
	}
	put8(pc, segment, to, (uint8_t) (drive + 1));
	for (unsigned n = 0; n < 11; n++) {
		put8(pc, segment, to + 1u + n, (uint8_t) out[n]);
	}
	put8(pc, segment, to + 0x0cu, info.attributes);
	put16(pc, segment, to + 0x17u, info.time);
	put16(pc, segment, to + 0x19u, info.date);
	put16(pc, segment, to + 0x1du, (uint16_t) info.size);
	put16(pc, segment, to + 0x1fu, (uint16_t) (info.size >> 16));
	AL = 0;
}

static void fcb(struct Pc* pc) {
	uint16_t const ds = SEG(X86_DS);
	bool const extended = get8(pc, ds, DX) == 0xff;
	unsigned const at = DX + (extended ? 7u : 0);
	uint8_t const attributes = extended ? get8(pc, ds, DX + 6u) : 0;
	char name[13], path[PC_PATH];
	struct PcInfo info;
	if (AH == 0x11 || AH == 0x12) {
		fcbFind(pc, at, attributes, AH == 0x11 ? 0 : get16(pc, ds, at + 0x0c));
		return;
	}
	fcbName(pc, at, name);
	uint8_t const drive = get8(pc, ds, at);
	char const letter = (char) ('A' + (drive ? (drive - 1) & 31 : pc->m.dos.drive));
	char const here[] = { letter, ':', '.', 0 };
	char directory[PC_PATH];
	char onDrive[16] = { letter, ':' };
	memcpy(onDrive + 2, name, sizeof(name));
	if (pcWhole(pc, here, directory) || pcWhole(pc, onDrive, path)) {
		AL = 0xff;
		return;
	}
	if (AH == 0x13 || AH == 0x17) {
		// Deleted, or renamed to the name at 11h, whose question marks keep what was there
		char pattern[11], found[13];
		spread(name, pattern);
		AL = 0xff;
		for (uint32_t from = 2; (from = look(pc, directory, pattern, 0, from, &info, found)); ) {
			if (AH == 0x13) {
				AL = info.attributes & 1 || !pcDiskRemove(pc, pcDiskFirst(directory) + (int) from - 3) ? AL : 0;
				continue;
			}
			char old[11], fresh[13];
			unsigned length = 0;
			spread(found, old);
			for (unsigned n = 0; n < 11; n++) {
				uint8_t c = get8(pc, ds, at + 0x11 + n);
				c = c == '?' ? (uint8_t) old[n] : c;
				if (n == 8 && c != ' ') {
					fresh[length++] = '.';
				}
				if (c > ' ') {
					fresh[length++] = (char) c;
				}
			}
			fresh[length] = 0;
			memcpy(onDrive + 2, fresh, sizeof(fresh));
			if (!pcWhole(pc, onDrive, path) && pcDiskFind(pc, path) < 0 && pcDiskRename(pc, pcDiskFirst(directory) + (int) from - 3, path) >= 0) {
				AL = 0;
			}
			break;
		}
		return;
	}
	int file = pcDiskFind(pc, path);
	if (AH == 0x16) {
		if (makePath(pc, path, attributes, &file) || !pcDiskInfo(pc, file, &info)) {
			AL = 0xff;
			return;
		}
		fcbOpened(pc, at, &info);
		AL = 0;
		return;
	}
	if (!pcDiskInfo(pc, file, &info) || info.attributes & PC_DIRECTORY) {
		AL = AH == 0x0f || AH == 0x10 || AH == 0x23 ? 0xff : 1;
		return;
	}
	uint16_t const wide = get16(pc, ds, at + 0x0e) ? get16(pc, ds, at + 0x0e) : 128;
	uint32_t const next = get16(pc, ds, at + 0x0c) * 128u + (get8(pc, ds, at + 0x20) & 0x7f);
	uint32_t const random = wide < 64 ? get32(pc, at + 0x21) : get32(pc, at + 0x21) & 0xffffff;
	uint32_t record = next;
	uint16_t count = 1;
	switch (AH) {
	case 0x0f:
		fcbOpened(pc, at, &info);
		AL = 0;
		return;
	case 0x10: AL = 0; return;
	case 0x23:
		record = (info.size + wide - 1) / wide;
		put16(pc, ds, at + 0x21, (uint16_t) record);
		put8(pc, ds, at + 0x23, (uint8_t) (record >> 16));
		AL = 0;
		return;
	case 0x24:
		put16(pc, ds, at + 0x21, (uint16_t) next);
		put8(pc, ds, at + 0x23, (uint8_t) (next >> 16));
		return;
	case 0x14: case 0x15:
		AL = fcbRecords(pc, file, at, record, &count, AH == 0x15);
		record += count;
		break;
	case 0x21: case 0x22:
		record = random;
		AL = fcbRecords(pc, file, at, record, &count, AH == 0x22);
		break;
	default:
		count = CX;
		AL = fcbRecords(pc, file, at, random, &count, AH == 0x28);
		CX = count;
		record = random + count;
		put16(pc, ds, at + 0x21, (uint16_t) record);
		put8(pc, ds, at + 0x23, (uint8_t) (record >> 16));
		break;
	}
	put16(pc, ds, at + 0x0c, (uint16_t) (record / 128));
	put8(pc, ds, at + 0x20, record % 128);
}

// --- Files by handle

// Where a file's bytes go or come from goes on past the segment's end: DOS counts from the paragraph DS:DX is in
#define SPAN(pc) (uint16_t) (SEG(X86_DS) + (DX >> 4)), DX & 15

static void readHandle(struct Pc* pc) {
	struct PcOpen* const o = opened(pc, BX);
	if (!o || (!o->device && o->mode == 1)) {
		fail(pc, o ? E_ACCESS : E_HANDLE);
		return;
	}
	if (o->device == CON && CX) {
		// (A line at a time; what doesn't fit is lost)
		int const all = pcReadLine(pc, PC_LINE - 3);
		if (all <= 0) {
			if (!all) {
				pcServiceAgain(pc, PC_DOS);
			}
			return;
		}
		pcPrint(pc, "\n");
		struct PcDos* const d = &pc->m.dos;
		d->line[d->typed++] = 13;
		d->line[d->typed++] = 10;
		uint16_t const count = d->typed < CX ? d->typed : CX;
		for (unsigned n = 0; n < count; n++) {
			put8(pc, SEG(X86_DS), DX + n, (uint8_t) d->line[n]);
		}
		AX = count;
	} else if (o->device) {
		AX = 0;
	} else {
		uint32_t const count = readTo(pc, o->file, o->at, SPAN(pc), CX);
		o->at += count;
		AX = (uint16_t) count;
	}
	done(pc, 0);
}

static void writeHandle(struct Pc* pc) {
	struct PcOpen* const o = opened(pc, BX);
	if (!o || (!o->device && o->mode == 0)) {
		fail(pc, o ? E_ACCESS : E_HANDLE);
		return;
	}
	if (o->device) {
		for (unsigned n = 0; n < CX && o->device == CON; n++) {
			typeOut(pc, get8(pc, SEG(X86_DS), DX + n));
		}
		AX = CX;
		done(pc, 0);
		return;
	}
	struct PcInfo info;
	int const file = changing(pc, o->file);
	if (file < 0 || !pcDiskInfo(pc, file, &info)) {
		fail(pc, E_ACCESS);
		return;
	}
	o->written = 1;
	if (!CX) {
		pcDiskResize(pc, file, o->at);
		AX = 0;
	} else {
		uint32_t const count = writeFrom(pc, file, o->at, SPAN(pc), CX);
		o->at += count;
		AX = (uint16_t) count;       // (fewer than asked: the disk is full)
	}
	done(pc, 0);
}

// A character by the calls without a handle: they are for handle 1 too, so that > gets them
static void characterOut(struct Pc* pc, uint8_t c) {
	struct PcOpen* const o = opened(pc, 1);
	if (!o || o->device == CON) {
		typeOut(pc, c);
	} else if (!o->device && o->mode) {
		int const file = changing(pc, o->file);
		if (file >= 0) {
			o->written = 1;
			o->at += pcDiskWrite(pc, file, o->at, &c, 1);
		}
	}
}

// The shell's own handle 1, which the program it starts next gets: a file from this place on, or NUL when there's none. And the screen again
void pcShellOutput(struct Pc* pc, int file, uint32_t at) {
	uint16_t handle;
	closeHandle(pc, 1);
	if (!openNew(pc, file, file < 0 ? NUL : FILE_, 1, &handle)) {
		opened(pc, handle)->at = at;
	}
}
void pcShellOutputBack(struct Pc* pc) {
	if (get8(pc, ROOT_PSP, 0x19)) {
		closeHandle(pc, 1);
		put8(pc, ROOT_PSP, 0x19, 0);
		pc->m.dos.open[0].uses++;
	}
}

static void seek(struct Pc* pc) {
	struct PcOpen* const o = opened(pc, BX);
	struct PcInfo info = { 0 };
	if (!o || AL > 2) {
		fail(pc, o ? E_FUNCTION : E_HANDLE);
		return;
	}
	if (!o->device) {
		pcDiskInfo(pc, o->file, &info);
		o->at = (AL == 0 ? 0 : AL == 1 ? o->at : info.size) + ((uint32_t) CX << 16 | DX);
	}
	DX = (uint16_t) (o->at >> 16);
	AX = (uint16_t) o->at;
	done(pc, 0);
}

static void control(struct Pc* pc) {
	struct PcOpen* const o = AL < 4 || AL == 6 || AL == 7 || AL == 10 ? opened(pc, BX) : NULL;
	struct PcInfo info = { 0 };
	if (!o && (AL < 4 || AL == 6 || AL == 7 || AL == 10)) {
		fail(pc, E_HANDLE);
		return;
	}
	switch (AL) {
	case 0: {
		static uint16_t const words[] = { 0, 0x80d3, 0x8084, 0x80c0, 0xa0c0, 0xc080, 0xc880 };
		pcDiskInfo(pc, o->file, &info);
		// (To DOS a CD's file is one of another machine's)
		DX = o->device ? words[o->device] : info.path && pcOnCd(info.path) ? 0x8040 | D : (uint16_t) ((info.path ? pcDriveOf(info.path) : C) | (o->written ? 0 : 0x40));
		AX = DX;
		break;
	}
	case 1: break;
	case 2: case 3:
		if (o->device != CD || !pcCdControl(pc, AL == 3)) {
			fail(pc, o->device == CD ? E_DATA : E_FUNCTION);
			return;
		}
		AX = CX;
		break;
	case 6:
		if (!o->device) {
			pcDiskInfo(pc, o->file, &info);
		}
		AL = o->device == CON ? (typedAny(pc) ? 0xff : 0) : !o->device && o->at < info.size ? 0xff : 0;
		break;
	case 7: AL = 0xff; break;
	case 8: case 9: {
		unsigned const drive = BL ? BL - 1u : pc->m.dos.drive;
		if (!pcCurrent(pc, drive) || (AL == 8 && drive == D)) {
			fail(pc, E_DRIVE);
			return;
		}
		if (AL == 8) {
			AX = drive == C;         // whether it can't be taken out
		} else {
			DX = drive == D ? 0x1000 : 0;
		}
		break;
	}
	case 10: DX = 0; break;
	case 14: AL = 0; break;
	default: fail(pc, E_FUNCTION); return;
	}
	done(pc, 0);
}

static void attributes(struct Pc* pc) {
	char path[PC_PATH];
	struct PcInfo info;
	uint16_t const error = named(pc, SEG(X86_DS), DX, path);
	int file = error ? -1 : pcDiskFind(pc, path);
	char const* const rest = !error && *path && path[1] == ':' ? path + 2 : path;
	if (!error && AL == 0 && (!*rest || !strcmp(rest, "\\"))) {
		AX = CX = PC_DIRECTORY;      // the root, which has no entry of its own
		done(pc, 0);
		return;
	}
	if (!pcDiskInfo(pc, file, &info)) {
		fail(pc, error ? error : hasParent(pc, path) ? E_FILE : E_PATH);
		return;
	}
	if (AL == 0) {
		CX = info.attributes;
		AX = CX;
	} else if (AL == 1 && !(CX & 0x18)) {
		uint8_t const kept = info.attributes & PC_DIRECTORY;     // (a folder takes the others, and stays one)
		if ((CX | kept) != info.attributes) {
			file = changing(pc, file);
			if (file < 0) {
				fail(pc, E_ACCESS);
				return;
			}
			pcDiskStamp(pc, file, info.date, info.time, (uint8_t) ((CL & 0x27) | kept));
		}
	} else {
		fail(pc, AL == 1 ? E_ACCESS : E_FUNCTION);
		return;
	}
	done(pc, 0);
}

static bool isEmpty(struct Pc* pc, const char* path) {
	struct PcInfo info;
	char name[13], every[11];
	memset(every, '?', 11);
	return !look(pc, path, every, 0x16, 2, &info, name);
}

uint16_t pcRename(struct Pc* pc, const char* from, const char* to) {
	struct PcInfo info;
	int const file = pcDiskFind(pc, from);
	if (!pcDiskInfo(pc, file, &info)) {
		return E_FILE;
	}
	if (!hasParent(pc, to)) {
		return E_PATH;
	}
	if (pcDiskFind(pc, to) >= 0 || (info.attributes & PC_DIRECTORY && !isEmpty(pc, from))) {
		return E_ACCESS;
	}
	int const now = changing(pc, file);
	return now < 0 || pcDiskRename(pc, now, to) < 0 ? E_ACCESS : 0;
}

static uint16_t rename_(struct Pc* pc) {
	char from[PC_PATH], to[PC_PATH];
	uint16_t error = named(pc, SEG(X86_DS), DX, from);
	error = error ? error : named(pc, SEG(X86_ES), DI, to);
	return error ? error : pcRename(pc, from, to);
}

uint16_t pcFolder(struct Pc* pc, const char* path, bool make) {
	struct PcInfo info;
	uint16_t onDate, onTime;
	int const file = pcDiskFind(pc, path);
	if (make) {
		if (!hasParent(pc, path)) {
			return E_PATH;
		}
		stamp(pc, &onDate, &onTime);
		return file >= 0 || pcIsRoot(path) || pcDiskMake(pc, path, PC_DIRECTORY, onDate, onTime) < 0 ? E_ACCESS : 0;
	}
	if (!pcDiskInfo(pc, file, &info) || !(info.attributes & PC_DIRECTORY)) {
		return E_PATH;
	}
	for (unsigned n = 0; n < 3; n++) {
		if (!strcmp(path, n < 2 ? pc->m.dos.onFloppy[n] : pc->m.dos.directory)) {
			return E_CURRENT;
		}
	}
	return !isEmpty(pc, path) || !pcDiskRemove(pc, file) ? E_ACCESS : 0;
}

static uint16_t folders(struct Pc* pc) {
	char path[PC_PATH];
	uint16_t const error = named(pc, SEG(X86_DS), DX, path);
	if (error) {
		return error == E_FILE ? E_PATH : error;
	}
	if (AH == 0x3b) {
		char name[PC_LINE];
		unsigned n = 0;
		for (; n < PC_LINE - 1 && (name[n] = (char) get8(pc, SEG(X86_DS), DX + n)); n++) {}
		name[n] = 0;
		return pcChangeTo(pc, name) ? 0 : E_PATH;
	}
	return pcFolder(pc, path, AH == 0x39);
}

static void country(struct Pc* pc) {
	static uint8_t const usa[24] = { 0, 0, '$', 0, 0, 0, 0, ',', 0, '.', 0, '-', 0, ':', 0, 0, 2, 0 };
	for (unsigned n = 0; n < 34; n++) {
		put8(pc, SEG(X86_DS), DX + n, n < sizeof(usa) ? usa[n] : 0);
	}
	farPut(pc, SEG(X86_DS), DX + 18, 0xf000, PC_UPPER_AT);
	AX = BX = 1;
	done(pc, 0);
}

// Handles as they are asked for: another one for the same open file, any free one or the one given
static uint16_t duplicate(struct Pc* pc, bool given) {
	struct PcOpen* const o = opened(pc, BX);
	uint16_t handle = given ? CX : 0;
	while (!given && handleAt(pc, handle) && pcRead8(pc, handleAt(pc, handle)) != 0xff) {
		handle++;
	}
	if (!o || !handleAt(pc, handle)) {
		return o ? E_HANDLES : E_HANDLE;
	}
	if (given && handle == BX) {
		return 0;
	}
	closeHandle(pc, handle);
	o->uses++;
	pcWrite8(pc, handleAt(pc, handle), pcRead8(pc, handleAt(pc, BX)));
	AX = given ? AX : handle;
	return 0;
}

static uint16_t handleRoom(struct Pc* pc) {
	uint16_t const psp = pc->m.dos.psp, had = get16(pc, psp, 0x32);
	uint16_t segment, largest;
	if (BX <= had) {
		return 0;
	}
	uint16_t const error = allocate(pc, (uint16_t) ((BX + 15u) / 16), psp, &segment, &largest);
	if (error) {
		return error;
	}
	for (uint16_t n = 0; n < BX; n++) {
		put8(pc, segment, n, n < had ? pcRead8(pc, handleAt(pc, n)) : 0xff);
	}
	put16(pc, psp, 0x32, BX);
	farPut(pc, psp, 0x34, segment, 0);
	return 0;
}

// Opens or makes a file as DOS 4's call and AH=5Bh ask: what to do if it's there, and if it isn't
static void openOrMake(struct Pc* pc, uint16_t segment, uint16_t offset, uint8_t action, uint8_t mode) {
	char path[PC_PATH];
	uint16_t handle = 0, error = named(pc, segment, offset, path), did = 1;
	if (!error) {
		if (pcDiskFind(pc, path) >= 0 || deviceOf(pc, path)) {
			error = (action & 15) == 1 ? openPath(pc, path, mode, &handle) : (action & 15) == 2 ? createPath(pc, path, CL, &handle) : E_EXISTS;
			did = (action & 15) == 1 ? 1 : 3;
		} else {
			error = action >> 4 == 1 ? createPath(pc, path, CL, &handle) : hasParent(pc, path) ? E_FILE : E_PATH;
			did = 2;
		}
	}
	if (error) {
		fail(pc, error);
		return;
	}
	CX = AH == 0x6c ? did : CX;
	AX = handle;
	done(pc, 0);
}

// --- INT 21h

static void dos(struct Pc* pc) {
	struct PcDos* const d = &pc->m.dos;
	char path[PC_PATH];
	uint16_t handle = 0, segment, largest = 0, error;
	unsigned year, month, day;
	struct PcInfo info;
	switch (AH) {
	case 0x00: terminate(pc, 0, 0, 0); break;
	case 0x01: case 0x07: case 0x08: {
		int const c = typedIn(pc);
		if (c < 0) {
			pcServiceAgain(pc, PC_DOS);
		} else if (c == 3 && AH != 0x07) {
			pcPrint(pc, "^C\n");
			terminate(pc, 0, 1, 0);
		} else {
			if (AH == 0x01) {
				characterOut(pc, (uint8_t) c);
			}
			AL = (uint8_t) c;
		}
		break;
	}
	case 0x02:
		characterOut(pc, DL);
		AL = DL;
		break;
	case 0x03: AL = 0; break;
	case 0x04: case 0x05: break;
	case 0x06:
		if (DL == 0xff) {
			int const c = typedIn(pc);
			setFlag(pc, X86_ZF, c < 0);
			AL = c < 0 ? 0 : (uint8_t) c;
		} else {
			characterOut(pc, DL);
			AL = DL;
		}
		break;
	case 0x09:
		for (unsigned n = 0; n < 0x10000 && get8(pc, SEG(X86_DS), DX + n) != '$'; n++) {
			characterOut(pc, get8(pc, SEG(X86_DS), DX + n));
		}
		AL = '$';
		break;
	case 0x0a: {
		uint8_t const most = get8(pc, SEG(X86_DS), DX);
		int const all = most ? pcReadLine(pc, most - 1u) : -1;
		if (!all) {
			pcServiceAgain(pc, PC_DOS);
		} else if (all > 0) {
			pcType(pc, 13);
			put8(pc, SEG(X86_DS), DX + 1u, (uint8_t) d->typed);
			for (unsigned n = 0; n <= d->typed; n++) {
				put8(pc, SEG(X86_DS), DX + 2 + n, n < d->typed ? (uint8_t) d->line[n] : 13);
			}
		}
		break;
	}
	case 0x0b: AL = typedAny(pc) ? 0xff : 0; break;
	case 0x0c:
		while (typedIn(pc) >= 0) {}
		if (AL == 1 || AL == 6 || AL == 7 || AL == 8 || AL == 10) {
			AH = AL;                 // (so that waiting for a key doesn't throw it away again)
			dos(pc);
		} else {
			AL = 0;
		}
		break;
	case 0x0d: break;
	case 0x0e:
		d->drive = pcCurrent(pc, DL) ? DL : d->drive;
		AL = 5;
		break;
	case 0x0f: case 0x10: case 0x11: case 0x12: case 0x13: case 0x14: case 0x15: case 0x16: case 0x17:
	case 0x21: case 0x22: case 0x23: case 0x24: case 0x27: case 0x28: fcb(pc); break;
	case 0x19: AL = d->drive; break;
	case 0x1a: d->dta = (uint32_t) SEG(X86_DS) << 16 | DX; break;
	case 0x1b: case 0x1c: {
		unsigned const drive = AH == 0x1c && DL ? DL - 1u : d->drive;
		if (!pcCurrent(pc, drive)) {
			AL = 0xff;
			break;
		}
		struct PcFat const* const f = drive < 2 ? pcFat(pc, drive) : NULL;
		put8(pc, DOS_DATA, MEDIA, f ? f->media : 0xf8);
		if (f) {
			AL = f->perCluster;
			CX = 512;
			DX = f->clusters;
			setSegment(pc, X86_DS, DOS_DATA);
			BX = MEDIA;
			break;
		}
		uint32_t const sectors = pcCdSectors(pc);
		AL = drive == D ? 1 : 2;
		CX = drive == D ? 2048 : 512;
		DX = drive == C ? DISK_CLUSTERS : sectors < 0xffff ? (uint16_t) sectors : 0xffff;
		setSegment(pc, X86_DS, DOS_DATA);
		BX = MEDIA;
		break;
	}
	case 0x25: farPut(pc, 0, AL * 4u, SEG(X86_DS), DX); break;
	case 0x26: case 0x55:
		for (unsigned n = 0; n < 0x100; n++) {
			put8(pc, DX, n, get8(pc, d->psp, n));
		}
		for (unsigned n = 0; n < 3; n++) {
			farCopy(pc, DX, 0x0a + n * 4, 0, (0x22 + n) * 4);
		}
		farPut(pc, DX, 0x34, DX, 0x18);
		put16(pc, DX, 0x16, AH == 0x55 ? d->psp : 0);
		if (AH == 0x55) {
			put16(pc, DX, 0x02, SI);
			for (uint16_t n = 0; n < 20; n++) {
				struct PcOpen* const o = opened(pc, n);
				if (o) {
					o->uses++;
				}
			}
			d->psp = DX;
		}
		break;
	case 0x29: {
		uint8_t result;
		SI = (uint16_t) toFcb(pc, SEG(X86_DS), SI, SEG(X86_ES), DI, AL, &result);
		AL = result;
		break;
	}
	case 0x2a:
		date(pc, &year, &month, &day);
		CX = (uint16_t) year;
		DH = (uint8_t) month;
		DL = (uint8_t) day;
		AL = (uint8_t) ((d->days + 2) % 7);   // (1 January 1980 was a Tuesday)
		break;
	case 0x2b: {
		AL = 0xff;
		if (CX >= 1980 && CX < 2100 && DH >= 1 && DH <= 12 && DL >= 1 && DL <= monthDays(CX, DH)) {
			unsigned days = DL - 1u;
			for (unsigned y = 1980; y < CX; y++) {
				days += 365u + leap(y);
			}
			for (unsigned m = 1; m < DH; m++) {
				days += monthDays(CX, m);
			}
			d->days = (uint16_t) days;
			AL = 0;
		}
		break;
	}
	case 0x2c: {
		uint32_t const time = hundredths(pc);
		CH = (uint8_t) (time / 360000);
		CL = (uint8_t) (time / 6000 % 60);
		DH = (uint8_t) (time / 100 % 60);
		DL = (uint8_t) (time % 100);
		break;
	}
	case 0x2d: {
		AL = 0xff;
		if (CH < 24 && CL < 60 && DH < 60 && DL < 100) {
			uint64_t const time = CH * 360000u + CL * 6000u + DH * 100u + DL;
			uint32_t const ticks = (uint32_t) ((time * 1193182 + 6553599) / 6553600);
			setBda16(pc, 0x6c, (uint16_t) ticks);
			setBda16(pc, 0x6e, (uint16_t) (ticks >> 16));
			AL = 0;
		}
		break;
	}
	case 0x2e: d->verify = AL & 1; break;
	case 0x2f:
		setSegment(pc, X86_ES, (uint16_t) (d->dta >> 16));
		BX = (uint16_t) d->dta;
		break;
	case 0x30:
		AX = 5;
		BX = CX = 0;
		break;
	case 0x31: terminate(pc, AL, 3, DX < 6 ? 6 : DX); break;
	case 0x33:
		switch (AL) {
		case 0: DL = d->breaks; break;
		case 1: d->breaks = DL & 1; break;
		case 5: DL = C + 1; break;
		case 6: BX = 5; DX = 0; break;
		default: AL = 0xff; break;
		}
		break;
	case 0x34:
		setSegment(pc, X86_ES, DOS_DATA);
		BX = IN_DOS;
		break;
	case 0x35:
		BX = get16(pc, 0, AL * 4u);
		setSegment(pc, X86_ES, get16(pc, 0, AL * 4u + 2));
		break;
	case 0x36: {
		unsigned const drive = DL ? DL - 1u : d->drive;
		uint32_t const sectors = pcCdSectors(pc);
		if (!pcCurrent(pc, drive) || (drive == D && !sectors)) {
			AX = 0xffff;
			break;
		}
		if (drive < 2 && !pc->m.floppies.folder[drive]) {
			struct PcFat const* const f = pcFat(pc, drive);
			AX = f ? f->perCluster : 0xffff;
			BX = f ? pcFatFree(f) : BX;
			CX = f ? 512 : CX;
			DX = f ? f->clusters : DX;
			break;
		}
		if (drive == D) {
			AX = 1;
			BX = 0;
			CX = 2048;
			DX = sectors < 0xffff ? (uint16_t) sectors : 0xffff;
			break;
		}
		AX = PC_DISK_BLOCK / 512;
		BX = (uint16_t) (pcDiskFree(pc) / PC_DISK_BLOCK);
		CX = 512;
		DX = DISK_CLUSTERS;
		break;
	}
	case 0x37:
		if (AL == 0) {
			DL = '/';
		}
		AL = AL <= 1 ? 0 : 0xff;
		break;
	case 0x38:
		if (DX == 0xffff) {
			done(pc, AL == 1 ? 0 : E_FILE);
		} else {
			country(pc);
		}
		break;
	case 0x39: case 0x3a: case 0x3b: done(pc, folders(pc)); break;
	case 0x3c:
		error = named(pc, SEG(X86_DS), DX, path);
		error = error ? error : createPath(pc, path, CL, &handle);
		AX = handle;
		done(pc, error);
		break;
	case 0x3d:
		error = named(pc, SEG(X86_DS), DX, path);
		error = error ? error : openPath(pc, path, AL, &handle);
		AX = handle;
		done(pc, error);
		break;
	case 0x3e: done(pc, closeHandle(pc, BX)); break;
	case 0x3f: readHandle(pc); break;
	case 0x40: writeHandle(pc); break;
	case 0x41: {
		error = named(pc, SEG(X86_DS), DX, path);
		int const file = error ? -1 : pcDiskFind(pc, path);
		if (!error && !pcDiskInfo(pc, file, &info)) {
			error = hasParent(pc, path) ? E_FILE : E_PATH;
		} else if (!error) {
			error = info.attributes & (PC_DIRECTORY | 1) || !pcDiskRemove(pc, file) ? E_ACCESS : 0;
		}
		done(pc, error);
		break;
	}
	case 0x42: seek(pc); break;
	case 0x43: attributes(pc); break;
	case 0x44: control(pc); break;
	case 0x45: done(pc, duplicate(pc, false)); break;
	case 0x46: done(pc, duplicate(pc, true)); break;
	case 0x47: {
		const char* now = pcCurrent(pc, DL ? DL - 1u : d->drive);
		if (!now) {
			fail(pc, E_DRIVE);
			break;
		}
		now += pcDriveOf(now) == C ? 0 : now[2] ? 3 : 2;
		for (unsigned n = 0; n == 0 || now[n - 1]; n++) {
			put8(pc, SEG(X86_DS), SI + n, (uint8_t) now[n]);
		}
		AX = 0x100;
		done(pc, 0);
		break;
	}
	case 0x48:
		error = allocate(pc, BX, d->psp, &segment, &largest);
		if (error) {
			BX = largest;
			fail(pc, error);
		} else {
			AX = segment;
			done(pc, 0);
		}
		break;
	case 0x49: done(pc, release(pc, SEG(X86_ES))); break;
	case 0x4a:
		error = resize(pc, SEG(X86_ES), BX, &largest);
		BX = error == E_MEMORY ? largest : BX;
		done(pc, error);
		break;
	case 0x4b: execute(pc); break;
	case 0x4c: terminate(pc, AL, 0, 0); break;
	case 0x4d:
		AX = d->exit;
		d->exit = 0;
		done(pc, 0);
		break;
	case 0x4e: findFirst(pc); break;
	case 0x4f: findNext(pc); break;
	case 0x50: d->psp = BX; break;
	case 0x51: case 0x62: BX = d->psp; break;
	case 0x52:
		setSegment(pc, X86_ES, DOS_DATA);
		BX = LIST;
		break;
	case 0x54: AL = d->verify; break;
	case 0x56: done(pc, rename_(pc)); break;
	case 0x57: {
		struct PcOpen* const o = opened(pc, BX);
		if (!o || AL > 1) {
			fail(pc, o ? E_FUNCTION : E_HANDLE);
			break;
		}
		info = (struct PcInfo) { .date = PC_DISK_DATE };
		bool const there = !o->device && pcDiskInfo(pc, o->file, &info);
		if (AL == 0) {
			CX = info.time;
			DX = info.date;
		} else if (there) {
			int const file = changing(pc, o->file);
			if (file >= 0) {
				pcDiskStamp(pc, file, DX, CX, info.attributes);
				o->written = 0;      // (closing it leaves the date given)
			}
		}
		done(pc, 0);
		break;
	}
	case 0x58:
		if (AL == 0) {
			AX = d->strategy;
		} else if (AL == 1) {
			d->strategy = BL & 3;
		} else if (AL == 2) {
			AL = 0;                  // no upper memory
		} else {
			fail(pc, E_FUNCTION);
			break;
		}
		done(pc, 0);
		break;
	case 0x59:
		AX = d->error;
		BH = AX == E_FILE || AX == E_PATH || AX == E_NO_MORE ? 8 : AX == E_MEMORY ? 1 : 7;
		BL = 3;
		CH = 2;
		break;
	case 0x5a: {
		// A new name behind the folder given
		uint16_t end = DX;
		while (get8(pc, SEG(X86_DS), end)) {
			end++;
		}
		if (end != DX && get8(pc, SEG(X86_DS), end - 1u) != '\\') {
			put8(pc, SEG(X86_DS), end++, '\\');
		}
		error = E_ACCESS;
		for (unsigned n = 0; n < 1000; n++) {
			char name[9];
			snprintf(name, sizeof(name), "TMP%05u", n);
			for (unsigned i = 0; i < 9; i++) {
				put8(pc, SEG(X86_DS), end + i, (uint8_t) name[i]);
			}
			error = named(pc, SEG(X86_DS), DX, path);
			if (error || pcDiskFind(pc, path) < 0) {
				error = error ? error : createPath(pc, path, CL, &handle);
				break;
			}
		}
		AX = handle;
		done(pc, error);
		break;
	}
	case 0x5b: openOrMake(pc, SEG(X86_DS), DX, 0x10, 2); break;
	case 0x5c: case 0x68: done(pc, opened(pc, BX) ? 0 : E_HANDLE); break;
	case 0x60:
		error = named(pc, SEG(X86_DS), SI, path);
		if (!error) {
			char full[PC_PATH + 3];
			pcFull(path, full);
			for (unsigned n = 0; n == 0 || full[n - 1]; n++) {
				put8(pc, SEG(X86_ES), DI + n, (uint8_t) full[n]);
			}
		}
		done(pc, error);
		break;
	case 0x66:
		BX = DX = 437;
		done(pc, AL == 1 || AL == 2 ? 0 : E_FUNCTION);
		break;
	case 0x67: done(pc, handleRoom(pc)); break;
	case 0x6c: openOrMake(pc, SEG(X86_DS), SI, DL, BL); break;
	case 0x18: case 0x1d: case 0x1e: case 0x20: AL = 0; break;
	case 0x1f: case 0x32: AL = 0xff; break;
	default:
		if (AH > 0x6c) {
			AL = 0;
		} else {
			fail(pc, E_FUNCTION);
		}
		break;
	}
}

// There are no sectors under these files but the first, which says how large the disk is: programs tell one PC from another by it
static void absolute(struct Pc* pc, bool write) {
	bool const large = CX == 0xffff;
	uint32_t const sector = large ? get16(pc, SEG(X86_DS), BX) | (uint32_t) get16(pc, SEG(X86_DS), BX + 2u) << 16 : DX;
	unsigned const count = large ? get16(pc, SEG(X86_DS), BX + 4u) : CX;
	uint16_t const segment = large ? get16(pc, SEG(X86_DS), BX + 8u) : SEG(X86_DS), at = large ? get16(pc, SEG(X86_DS), BX + 6u) : BX;
	unsigned const drive = AL;
	if (drive < 2) {
		uint8_t data[512];
		bool fine = pcFloppySize(pc, AL) != 0;
		AX = fine ? 0x0408 : 0x8002;
		for (unsigned i = 0; i < count && fine; i++) {
			uint16_t const to = (uint16_t) (segment + i * 32);
			for (unsigned n = 0; n < 512 && write; n++) {
				data[n] = get8(pc, to, at + n);
			}
			fine = pcFloppySector(pc, drive, sector + i, data, write);
			for (unsigned n = 0; n < 512 && fine && !write; n++) {
				put8(pc, to, at + n, data[n]);
			}
		}
		if (write) {
			pc->fat[drive].known = 0;
		}
		AX = fine ? 0 : AX;
		setFlag(pc, X86_CF, !fine);
		return;
	}
	static uint8_t const first[] = {
		0xeb, 0x3c, 0x90, 'A', 'R', 'Q', 'D', 'O', 'S', ' ', ' ', 0x00, 0x02, PC_DISK_BLOCK / 512, 0x01, 0x00, 0x02, 0x00, 0x02,
		DISK_CLUSTERS * (PC_DISK_BLOCK / 512) & 0xff, DISK_CLUSTERS * (PC_DISK_BLOCK / 512) >> 8, 0xf8, 0x7d, 0x00, 0x3f, 0x00, 0x10, 0x00,
		0, 0, 0, 0, 0, 0, 0, 0, 0x80, 0, 0x29, 0, 0, 0, 0, 'N', 'O', ' ', 'N', 'A', 'M', 'E', ' ', ' ', ' ', ' ', 'F', 'A', 'T', '1', '6', ' ', ' ', ' ',
	};
	bool const good = !write && AL == C && !sector && count == 1;
	for (unsigned n = 0; n < 512 && good; n++) {
		put8(pc, segment, at + n, n < sizeof(first) ? first[n] : n == 510 ? 0x55 : n == 511 ? 0xaa : 0);
	}
	AX = good ? 0 : AL != C ? 0x0201 : write ? 0x0300 : 0x0408;
	setFlag(pc, X86_CF, !good);
}

// DOS keeps the caller's registers on the caller's stack while it works, and the results go to them there. Nothing should look at what is left
// of them, but a program may take one for a value it never set
static void keep(struct Pc* pc) {
	uint16_t const kept[] = { SEG(X86_ES), SEG(X86_DS), BP, DI, SI, DX, CX, BX, AX };
	for (unsigned n = 0; n < sizeof(kept) / sizeof(*kept); n++) {
		put16(pc, SEG(X86_SS), (uint16_t) (SP - 2 * (n + 1)), kept[n]);
	}
}
static void dosKept(struct Pc* pc) {
	// (These few don't: interrupts may ask for them at any time)
	if (AH == 0x33 || AH == 0x50 || AH == 0x51 || AH == 0x62 || AH == 0x64) {
		dos(pc);
		return;
	}
	uint16_t const segment = SEG(X86_SS), at = SP;
	keep(pc);
	// (And where they are: a program that ends goes back to its parent's. Loaders call DOS just for that before they start what they loaded)
	farPut(pc, pc->m.dos.psp, 0x2e, segment, (uint16_t) (at - 18));
	dos(pc);
	if (SEG(X86_SS) == segment && SP == at) {
		keep(pc);
	}
}

void pcDosService(struct Pc* pc, int service) {
	switch (service) {
	case PC_DOS: dosKept(pc); break;
	case PC_DOS_END: terminate(pc, 0, 0, 0); break;
	case PC_DOS_BREAK: terminate(pc, 0, 1, 0); break;
	case PC_DOS_STAY: terminate(pc, 0, 3, (uint16_t) ((DX + 15u) / 16)); break;
	case PC_DIVIDE:
		pcPrint(pc, "\nDivide overflow\n");
		terminate(pc, 0, 1, 0);
		break;
	case PC_FAST_OUT: typeOut(pc, AL); break;
	case PC_COMMAND: {
		// A line for the command interpreter, without another one
		char line[PC_LINE] = "";
		unsigned const length = get8(pc, SEG(X86_DS), SI);
		for (unsigned n = 0; n < length && n < PC_LINE - 1 && (line[n] = (char) get8(pc, SEG(X86_DS), SI + 1u + n)) != 13; n++) {
			line[n + 1] = 0;
		}
		line[strcspn(line, "\r")] = 0;
		pcShellCommand(pc, line);
		break;
	}
	case PC_ABSOLUTE: case PC_ABSOLUTE_WRITE: absolute(pc, service == PC_ABSOLUTE_WRITE); break;
	default: break;
	}
}

void pcShellFrame(struct Pc* pc) {
	setSegment(pc, X86_SS, DOS_DATA);
	SP = STACK;
	push16(pc, X86_IF | 0xf002);
	push16(pc, PC_ROM >> 4);
	push16(pc, PC_SERVICES + PC_SHELL * PC_SERVICE_SIZE);
}

// Another disc: what was open on the last one is gone
void pcDosNewCd(struct Pc* pc) {
	struct PcDos* const d = &pc->m.dos;
	for (unsigned n = 0; n < PC_OPEN_FILES; n++) {
		if (!d->open[n].device && d->open[n].file >= PC_DISK_FILES + (int) pc->givenOwn && !pcIsFat(d->open[n].file)) {
			d->open[n].file = -1;
		}
	}
	memset(d->onCd, 0, PC_PATH);
	memcpy(d->onCd, "D:", 3);
}

// --- The start

void pcDosStart(struct Pc* pc) {
	struct PcDos* const d = &pc->m.dos;
	static char const environment[] = "COMSPEC=C:\\COMMAND.COM\0PATH=C:\\\0PROMPT=$P$G\0";
	char cards[3][64] = { "", "", "" };
	pcSoundVariable(pc, cards[0], sizeof(cards[0]));
	pcGusVariable(pc, cards[1], sizeof(cards[1]));
	if (cards[1][0]) {
		strcpy(cards[2], "ULTRADIR=C:\\ULTRASND");   // (where Gravis's own files go)
	}
	memset(d, 0, sizeof(*d));
	d->days = 3653;                  // 1 January 1990
	d->psp = ROOT_PSP;
	d->drive = C;
	memcpy(d->onCd, "D:", 3);
	memcpy(d->onFloppy[0], "A:", 3);
	memcpy(d->onFloppy[1], "B:", 3);
	d->open[0] = (struct PcOpen) { .file = -1, .uses = 3, .mode = 2, .device = CON };
	d->open[1] = (struct PcOpen) { .file = -1, .uses = 1, .mode = 2, .device = AUX };
	d->open[2] = (struct PcOpen) { .file = -1, .uses = 1, .mode = 2, .device = PRN };
	for (unsigned n = 0x700; n < 0xb00; n++) {
		pcWrite8(pc, n, 0);
	}
	for (unsigned n = 0; n < sizeof(environment); n++) {
		put8(pc, PC_MASTER_ENV, n, (uint8_t) environment[n]);
	}
	unsigned end = sizeof(environment) - 1;
	for (unsigned card = 0; card < 3; card++) {
		for (const char* c = cards[card]; *c; c++) {
			put8(pc, PC_MASTER_ENV, end++, (uint8_t) *c);
		}
		end += cards[card][0] != 0;
		put8(pc, PC_MASTER_ENV, end - 1, 0);
	}
	put8(pc, PC_MASTER_ENV, end, 0);
	put8(pc, DOS_DATA, MEDIA, 0xf8);
	put16(pc, DOS_DATA, LIST - 2, FIRST_BLOCK);
	for (unsigned n = 0; n < 0x22; n++) {
		put8(pc, DOS_DATA, LIST + n, 0xff);
	}
	put16(pc, DOS_DATA, LIST + 0x10, 512);
	put16(pc, DOS_DATA, LIST + 0x20, 0x0503);
	uint16_t const first = pcHasDrivers(pc) ? FIRST_HIGH_FREE : FIRST_FREE;
	// (The shell's own two, its prefix and its variables: programs that look for the variables go on from the one before its prefix)
	block(pc, ROOT_PSP - 1, 'M', ROOT_PSP, PC_MASTER_ENV - 1 - ROOT_PSP);
	block(pc, PC_MASTER_ENV - 1, 'M', ROOT_PSP, FIRST_BLOCK - PC_MASTER_ENV);
	block(pc, FIRST_BLOCK, 'M', SYSTEM, (uint16_t) (first - FIRST_BLOCK - 1));
	block(pc, first, 'Z', 0, (uint16_t) (memoryEnd(pc) - first - 1));
	prefix(pc, ROOT_PSP, memoryEnd(pc), ROOT_PSP, PC_MASTER_ENV);
	for (unsigned n = 0; n < 5; n++) {
		put8(pc, ROOT_PSP, 0x18 + n, n < 3 ? 0 : (uint8_t) (n - 2));
	}
	// (The shell's errors are its own, and it is its own parent: programs go up through the parents until those two are one)
	farPut(pc, ROOT_PSP, 0x12, ROOT_PSP, 0x50);
	pcShellStart(pc);
}

// A made-up state's numbers put in range
void pcDosLoaded(struct Pc* pc) {
	struct PcDos* const d = &pc->m.dos;
	for (unsigned n = 0; n < PC_OPEN_FILES; n++) {
		d->open[n].device = d->open[n].device <= CD ? d->open[n].device : NUL;
	}
	d->batch = d->batch <= PC_BATCHES ? d->batch : 0;
	for (unsigned n = 0; n < PC_BATCHES; n++) {
		d->batches[n].arguments[PC_LINE - 1] = d->batches[n].arguments[PC_LINE - 2] = 0;
	}
	d->onCd[PC_PATH - 1] = d->onFloppy[0][PC_PATH - 1] = d->onFloppy[1][PC_PATH - 1] = 0;
	if (d->psp) {                    // (a program in the BIOS's place has no DOS)
		memcpy(d->onCd, "D:", 2);
		memcpy(d->onFloppy[0], "A:", 2);
		memcpy(d->onFloppy[1], "B:", 2);
		d->drive = pcCurrent(pc, d->drive) ? d->drive : C;
	}
	d->directory[PC_PATH - 1] = d->line[PC_LINE - 1] = 0;
	d->typed = d->typed < PC_LINE ? d->typed : 0;
	d->code = d->code <= 2 ? d->code : 0;
	d->codeCount = d->codeCount <= sizeof(d->codes) ? d->codeCount : 0;
	d->colored = d->colored != 0;
}
