/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "service.h"

#include <stdio.h>
#include <string.h>

enum { END = 0xff8, LAST = 0xfff, ENTRY = 32, PER_SECTOR = 512 / ENTRY };

static uint16_t word(const uint8_t* at) { return (uint16_t) (at[0] | at[1] << 8); }
static void setWord(uint8_t* at, uint16_t data) { at[0] = (uint8_t) data; at[1] = (uint8_t) (data >> 8); }

static uint16_t next(const struct PcFat* f, uint16_t cluster) {
	unsigned const at = cluster + cluster / 2u;
	uint16_t const two = word(f->table + at);
	return cluster & 1 ? two >> 4 : two & 0xfff;
}
static void link(struct PcFat* f, uint16_t cluster, uint16_t to) {
	unsigned const at = cluster + cluster / 2u;
	uint16_t const two = word(f->table + at);
	setWord(f->table + at, cluster & 1 ? (uint16_t) ((two & 0x000f) | to << 4) : (uint16_t) ((two & 0xf000) | to));
}
static bool inside(const struct PcFat* f, uint16_t cluster) { return cluster >= 2 && cluster < f->clusters + 2; }
static uint32_t sectorOf(const struct PcFat* f, uint16_t cluster) { return f->data + (cluster - 2u) * f->perCluster; }

// Both of the disk's tables, as far as they changed
static bool keep(struct Pc* pc, unsigned drive, struct PcFat* f) {
	uint8_t there[512];
	bool good = true;
	for (unsigned n = 0; n < f->perFat; n++) {
		if (!pcFloppySector(pc, drive, f->firstFat + n, there, false) || !memcmp(there, f->table + n * 512, 512)) {
			continue;
		}
		for (unsigned copy = 0; copy < f->copies; copy++) {
			good &= pcFloppySector(pc, drive, f->firstFat + copy * f->perFat + n, f->table + n * 512, true);
		}
	}
	return good;
}

// --- What is on the disk

static void nameOf(const uint8_t* entry, char* to) {
	unsigned at = 0;
	for (unsigned n = 0; n < 11; n++) {
		if (n == 8 && entry[8] > ' ') {
			to[at++] = '.';
		}
		if (entry[n] > ' ') {
			to[at++] = n == 0 && entry[0] == 5 ? (char) 0xe5 : (char) entry[n];
		}
	}
	to[at] = 0;
}

// One sector of a directory: false at its last entry
static bool take(struct Pc* pc, unsigned drive, struct PcFat* f, uint32_t sector, const char* path) {
	uint8_t data[512];
	if (!pcFloppySector(pc, drive, sector, data, false)) {
		return false;
	}
	for (unsigned n = 0; n < PER_SECTOR; n++) {
		const uint8_t* const e = data + n * ENTRY;
		char name[14];
		if (!e[0]) {
			return false;
		}
		if (e[0] == 0xe5 || e[0] == '.') {
			continue;
		}
		nameOf(e, name);
		if (e[11] & 8) {
			if (e[11] != 15 && !f->label[0] && !path[2]) {
				memcpy(f->label, name, sizeof(f->label) - 1);
			}
			continue;
		}
		if (f->count == PC_FAT_MOST || sector * PER_SECTOR + n >= PC_FAT_PLACES || !name[0] || strlen(path) + strlen(name) + 2 > PC_PATH) {
			continue;
		}
		struct PcFatFile* const file = &f->files[f->count++];
		memset(file, 0, sizeof(*file));
		snprintf(file->path, PC_PATH, "%.*s\\%s", PC_PATH - 14, path, name);
		file->attributes = e[11];
		file->time = word(e + 22);
		file->date = word(e + 24);
		file->cluster = word(e + 26);
		file->size = e[11] & PC_DIRECTORY ? 0 : word(e + 28) | (uint32_t) word(e + 30) << 16;
		file->place = sector * PER_SECTOR + n;
		f->at[file->place] = f->count;
	}
	return true;
}

static bool shaped(struct PcFat* f, const uint8_t* boot, uint32_t size) {
	// The boot sector says how, if it does; the first DOS's don't, and what they are goes by the size
	static struct { uint16_t kb; uint8_t perCluster, perFat; uint16_t entries; } const shapes[] = {
		{ 160, 1, 1, 64 }, { 180, 1, 2, 64 }, { 320, 2, 1, 112 }, { 360, 2, 2, 112 }, { 720, 2, 3, 112 }, { 1200, 1, 7, 224 },
		{ 1440, 1, 9, 224 }, { 2880, 2, 9, 240 },
	};
	unsigned entries = word(boot + 17), sectors = word(boot + 19);
	f->perCluster = boot[13];
	f->firstFat = word(boot + 14);
	f->copies = boot[16];
	f->perFat = boot[22];
	if (word(boot + 11) != 512 || !f->perCluster || f->perCluster & (f->perCluster - 1) || !f->firstFat || f->firstFat > 64 || !f->copies ||
			f->copies > 2 || !entries || entries % PER_SECTOR || !f->perFat || f->perFat > sizeof(f->table) / 512 || word(boot + 22) > 255 ||
			!sectors || sectors > size / 512) {
		unsigned n = 0;
		for (; n < sizeof(shapes) / sizeof(*shapes) && shapes[n].kb != size / 1024; n++) {}
		if (n == sizeof(shapes) / sizeof(*shapes)) {
			return false;
		}
		f->perCluster = shapes[n].perCluster;
		f->perFat = shapes[n].perFat;
		entries = shapes[n].entries;
		f->firstFat = 1;
		f->copies = 2;
		sectors = size / 512;
	}
	f->root = (uint16_t) (f->firstFat + f->copies * f->perFat);
	f->rootSectors = (uint16_t) (entries / PER_SECTOR);
	f->data = (uint16_t) (f->root + f->rootSectors);
	if (f->data >= sectors) {
		return false;
	}
	unsigned const clusters = (sectors - f->data) / f->perCluster, room = f->perFat * 512u * 2 / 3;
	f->clusters = (uint16_t) (clusters + 2 > room ? room - 2 : clusters);
	return f->clusters && f->clusters < 0xff0;
}

struct PcFat* pcFat(struct Pc* pc, unsigned drive) {
	struct PcFat* const f = &pc->fat[drive];
	uint32_t const size = pcFloppySize(pc, drive);
	if (!size) {
		f->known = 0;
		return NULL;
	}
	if (f->known) {
		return f->good ? f : NULL;
	}
	uint8_t boot[512];
	memset(f, 0, sizeof(*f));
	f->known = 1;
	if (!pcFloppySector(pc, drive, 0, boot, false) || !shaped(f, boot, size)) {
		return NULL;
	}
	for (unsigned n = 0; n < f->perFat; n++) {
		if (!pcFloppySector(pc, drive, f->firstFat + n, f->table + n * 512, false)) {
			return NULL;
		}
	}
	// (A game's own kind of disk has something else where the table's first bytes are)
	f->media = f->table[0];
	if (f->media < 0xf0 || f->table[1] != 0xff) {
		return NULL;
	}
	f->good = 1;
	char path[PC_PATH] = { (char) ('A' + drive), ':' };
	for (unsigned n = 0; n < f->rootSectors && take(pc, drive, f, f->root + n, path); n++) {}
	// (Every directory found is looked through in its turn, each cluster once at most)
	uint8_t seen[0x1000 / 8] = { 0 };
	for (unsigned n = 0; n < f->count; n++) {
		if (!(f->files[n].attributes & PC_DIRECTORY)) {
			continue;
		}
		memcpy(path, f->files[n].path, PC_PATH);
		bool more = true;
		for (uint16_t c = f->files[n].cluster; more && inside(f, c) && !(seen[c / 8] >> (c & 7) & 1); c = next(f, c)) {
			seen[c / 8] |= (uint8_t) (1 << (c & 7));
			for (unsigned i = 0; i < f->perCluster && more; i++) {
				more = take(pc, drive, f, sectorOf(f, c) + i, path);
			}
		}
	}
	return f;
}

static struct PcFatFile* fileOf(struct Pc* pc, int file, unsigned* drive, struct PcFat** f) {
	*drive = (unsigned) (file - PC_FAT_FILES) / PC_FAT_DRIVE;
	unsigned const place = (unsigned) (file - PC_FAT_FILES) % PC_FAT_DRIVE;
	*f = *drive < 2 && place < PC_FAT_PLACES ? pcFat(pc, *drive) : NULL;
	return *f && (*f)->at[place] ? &(*f)->files[(*f)->at[place] - 1] : NULL;
}
static int numberOf(unsigned drive, uint32_t place) { return (int) (PC_FAT_FILES + drive * PC_FAT_DRIVE + place); }

int pcFatFind(struct Pc* pc, const char* path) {
	unsigned const drive = pcDriveOf(path);
	struct PcFat const* const f = pcFat(pc, drive);
	for (unsigned n = 0; f && n < f->count; n++) {
		if (!strcmp(f->files[n].path, path)) {
			return numberOf(drive, f->files[n].place);
		}
	}
	return -1;
}

bool pcFatInfo(struct Pc* pc, int file, struct PcInfo* info) {
	unsigned drive;
	struct PcFat* f;
	struct PcFatFile const* const e = fileOf(pc, file, &drive, &f);
	if (e) {
		*info = (struct PcInfo) { e->path, e->size, e->date, e->time, e->attributes };
	}
	return e != NULL;
}

// --- What is in a file

// Its cluster at an index, 0 past its end
static uint16_t clusterAt(const struct PcFat* f, const struct PcFatFile* e, uint32_t index) {
	uint16_t c = e->cluster;
	for (uint32_t n = 0; inside(f, c) && n < f->clusters; n++, c = next(f, c)) {
		if (n == index) {
			return c;
		}
	}
	return 0;
}

uint32_t pcFatRead(struct Pc* pc, int file, uint32_t at, void* to, uint32_t size) {
	unsigned drive;
	struct PcFat* f;
	struct PcFatFile const* const e = fileOf(pc, file, &drive, &f);
	if (!e || at >= e->size) {
		return 0;
	}
	size = e->size - at < size ? e->size - at : size;
	uint32_t const bytes = f->perCluster * 512u;
	uint16_t c = clusterAt(f, e, at / bytes);
	uint32_t done = 0;
	for (uint32_t some; done < size; done += some) {
		uint8_t data[512];
		uint32_t const offset = (at + done) % 512;
		some = 512 - offset < size - done ? 512 - offset : size - done;
		if (!inside(f, c) || !pcFloppySector(pc, drive, sectorOf(f, c) + (at + done) % bytes / 512, data, false)) {
			break;
		}
		memcpy((uint8_t*) to + done, data + offset, some);
		c = (at + done + some) % bytes ? c : next(f, c);
	}
	return done;
}

uint16_t pcFatFree(const struct PcFat* f) {
	uint16_t left = 0;
	for (unsigned n = 2; n < f->clusters + 2u; n++) {
		left = (uint16_t) (left + !next(f, (uint16_t) n));
	}
	return left;
}

static uint16_t another(struct PcFat* f) {
	for (unsigned n = 2; n < f->clusters + 2u; n++) {
		if (!next(f, (uint16_t) n)) {
			link(f, (uint16_t) n, LAST);
			return (uint16_t) n;
		}
	}
	return 0;
}

static void letGo(struct PcFat* f, uint16_t c) {
	for (unsigned n = 0; inside(f, c) && n < f->clusters; n++) {
		uint16_t const after = next(f, c);
		link(f, c, 0);
		c = after;
	}
}

// A file's entry, as it is in the image from now on
static bool note(struct Pc* pc, unsigned drive, const struct PcFatFile* e) {
	uint8_t data[512], * const at = data + e->place % PER_SECTOR * ENTRY;
	if (!pcFloppySector(pc, drive, e->place / PER_SECTOR, data, false)) {
		return false;
	}
	at[11] = e->attributes;
	setWord(at + 22, e->time);
	setWord(at + 24, e->date);
	setWord(at + 26, e->cluster);
	setWord(at + 28, (uint16_t) e->size);
	setWord(at + 30, (uint16_t) (e->size >> 16));
	return pcFloppySector(pc, drive, e->place / PER_SECTOR, data, true);
}

// Clusters for so many bytes, no fewer and no more: how many bytes there's room for
static uint32_t reach(struct PcFat* f, struct PcFatFile* e, uint32_t size) {
	uint32_t const bytes = f->perCluster * 512u, want = (size + bytes - 1) / bytes;
	uint16_t c = e->cluster, before = 0;
	uint32_t n = 0;
	for (; n < want; n++) {
		if (!inside(f, c)) {
			c = another(f);
			if (!c) {
				break;
			}
			if (before) {
				link(f, before, c);
			} else {
				e->cluster = c;
			}
		}
		before = c;
		c = next(f, c);
	}
	letGo(f, c);
	if (before) {
		link(f, before, LAST);
	} else {
		e->cluster = 0;
	}
	return n * bytes;
}

uint32_t pcFatWrite(struct Pc* pc, int file, uint32_t at, const void* from, uint32_t size) {
	unsigned drive;
	struct PcFat* f;
	struct PcFatFile* const e = fileOf(pc, file, &drive, &f);
	if (!e || !size) {
		return 0;
	}
	if (at + size > e->size) {
		uint32_t const room = reach(f, e, at + size);
		size = room <= at ? 0 : room - at < size ? room - at : size;
		e->size = size ? at + size : e->size;
		reach(f, e, e->size);
	}
	uint32_t const bytes = f->perCluster * 512u;
	uint16_t c = clusterAt(f, e, at / bytes);
	uint32_t done = 0;
	for (uint32_t some; done < size; done += some) {
		uint8_t data[512];
		uint32_t const offset = (at + done) % 512, sector = inside(f, c) ? sectorOf(f, c) + (at + done) % bytes / 512 : 0;
		some = 512 - offset < size - done ? 512 - offset : size - done;
		if (!sector || (some < 512 && !pcFloppySector(pc, drive, sector, data, false))) {
			break;
		}
		memcpy(data + offset, (const uint8_t*) from + done, some);
		if (!pcFloppySector(pc, drive, sector, data, true)) {
			break;
		}
		c = (at + done + some) % bytes ? c : next(f, c);
	}
	return keep(pc, drive, f) && note(pc, drive, e) ? done : 0;
}

bool pcFatResize(struct Pc* pc, int file, uint32_t size) {
	unsigned drive;
	struct PcFat* f;
	struct PcFatFile* const e = fileOf(pc, file, &drive, &f);
	if (!e || reach(f, e, size) < size) {
		if (e) {
			reach(f, e, e->size);
			keep(pc, drive, f);
		}
		return false;
	}
	e->size = size;
	return keep(pc, drive, f) && note(pc, drive, e);
}

void pcFatStamp(struct Pc* pc, int file, uint16_t date, uint16_t time, uint8_t attributes) {
	unsigned drive;
	struct PcFat* f;
	struct PcFatFile* const e = fileOf(pc, file, &drive, &f);
	if (e) {
		e->date = date;
		e->time = time;
		e->attributes = (uint8_t) (attributes | (e->attributes & PC_DIRECTORY));
		note(pc, drive, e);
	}
}

// --- Names

static void spread(const char* name, uint8_t out[11]) {
	memset(out, ' ', 11);
	for (unsigned n = 0; *name && n < 11; name++) {
		if (*name == '.') {
			n = 8;
		} else {
			out[n++] = (uint8_t) *name;
		}
	}
	out[0] = out[0] == 0xe5 ? 5 : out[0];
}

// A free entry of the directory a path is in: its place, 0 for none
static uint32_t entryFree(struct Pc* pc, unsigned drive, struct PcFat* f, const char* path) {
	uint8_t data[512];
	const char* const slash = strrchr(path, '\\');
	if (slash - path == 2) {
		for (unsigned n = 0; n < f->rootSectors * PER_SECTOR; n++) {
			if (n % PER_SECTOR == 0 && !pcFloppySector(pc, drive, f->root + n / PER_SECTOR, data, false)) {
				return 0;
			}
			uint8_t const first = data[n % PER_SECTOR * ENTRY];
			if (!first || first == 0xe5) {
				return f->root * PER_SECTOR + n;
			}
		}
		return 0;
	}
	unsigned n = 0;
	for (; n < f->count && (strncmp(f->files[n].path, path, (size_t) (slash - path)) || f->files[n].path[slash - path]); n++) {}
	if (n == f->count) {
		return 0;
	}
	uint16_t c = f->files[n].cluster, before = 0;
	for (unsigned steps = 0; inside(f, c) && steps < f->clusters; steps++, before = c, c = next(f, c)) {
		for (unsigned i = 0; i < f->perCluster * PER_SECTOR; i++) {
			uint32_t const sector = sectorOf(f, c) + i / PER_SECTOR;
			if (i % PER_SECTOR == 0 && !pcFloppySector(pc, drive, sector, data, false)) {
				return 0;
			}
			uint8_t const first = data[i % PER_SECTOR * ENTRY];
			if (!first || first == 0xe5) {
				return sector < PC_FAT_PLACES / PER_SECTOR ? sector * PER_SECTOR + i % PER_SECTOR : 0;
			}
		}
	}
	// It gets another cluster
	c = before ? another(f) : 0;
	if (!c) {
		return 0;
	}
	if (sectorOf(f, c) >= PC_FAT_PLACES / PER_SECTOR) {
		link(f, c, 0);
		return 0;
	}
	link(f, before, c);
	memset(data, 0, sizeof(data));
	for (unsigned i = 0; i < f->perCluster; i++) {
		pcFloppySector(pc, drive, sectorOf(f, c) + i, data, true);
	}
	return keep(pc, drive, f) ? sectorOf(f, c) * PER_SECTOR : 0;
}

static bool putEntry(struct Pc* pc, unsigned drive, uint32_t place, const uint8_t entry[ENTRY]) {
	uint8_t data[512];
	if (!pcFloppySector(pc, drive, place / PER_SECTOR, data, false)) {
		return false;
	}
	memcpy(data + place % PER_SECTOR * ENTRY, entry, ENTRY);
	return pcFloppySector(pc, drive, place / PER_SECTOR, data, true);
}

int pcFatMake(struct Pc* pc, const char* path, uint8_t attributes, uint16_t date, uint16_t time) {
	unsigned const drive = pcDriveOf(path);
	struct PcFat* const f = pcFat(pc, drive);
	uint32_t const place = f ? entryFree(pc, drive, f, path) : 0;
	if (!place) {
		return -1;
	}
	uint8_t entry[ENTRY] = { 0 };
	spread(strrchr(path, '\\') + 1, entry);
	entry[11] = attributes;
	setWord(entry + 22, time);
	setWord(entry + 24, date);
	if (attributes & PC_DIRECTORY) {
		uint16_t const c = another(f);
		if (!c) {
			return -1;
		}
		char parent[PC_PATH] = "";
		memcpy(parent, path, (size_t) (strrchr(path, '\\') - path));
		uint16_t above = 0;
		for (unsigned n = 0; n < f->count; n++) {
			above = strcmp(f->files[n].path, parent) ? above : f->files[n].cluster;
		}
		uint8_t data[512] = { 0 };
		for (unsigned i = 1; i < f->perCluster; i++) {
			pcFloppySector(pc, drive, sectorOf(f, c) + i, data, true);
		}
		for (unsigned n = 0; n < 2; n++) {
			memcpy(data + n * ENTRY, entry, ENTRY);
			memset(data + n * ENTRY, ' ', 11);
			memset(data + n * ENTRY, '.', n + 1);
			setWord(data + n * ENTRY + 26, n ? above : c);
		}
		pcFloppySector(pc, drive, sectorOf(f, c), data, true);
		setWord(entry + 26, c);
		keep(pc, drive, f);
	}
	bool const good = putEntry(pc, drive, place, entry);
	f->known = 0;
	return good ? numberOf(drive, place) : -1;
}

static bool drop(struct Pc* pc, unsigned drive, uint32_t place) {
	uint8_t data[512];
	if (!pcFloppySector(pc, drive, place / PER_SECTOR, data, false)) {
		return false;
	}
	data[place % PER_SECTOR * ENTRY] = 0xe5;
	return pcFloppySector(pc, drive, place / PER_SECTOR, data, true);
}

int pcFatRename(struct Pc* pc, int file, const char* path) {
	unsigned drive;
	struct PcFat* f;
	struct PcFatFile const* const e = fileOf(pc, file, &drive, &f);
	if (!e || pcDriveOf(path) != drive) {
		return -1;
	}
	size_t const folder = (size_t) (strrchr(path, '\\') - path);
	bool const stays = (size_t) (strrchr(e->path, '\\') - e->path) == folder && !memcmp(path, e->path, folder);
	uint32_t const old = e->place, place = stays ? old : entryFree(pc, drive, f, path);
	uint8_t data[512];
	if (!place || !pcFloppySector(pc, drive, old / PER_SECTOR, data, false)) {
		return -1;
	}
	uint8_t* const entry = data + old % PER_SECTOR * ENTRY;
	spread(path + folder + 1, entry);
	bool const good = putEntry(pc, drive, place, entry) && (stays || drop(pc, drive, old));
	f->known = 0;
	return good ? numberOf(drive, place) : -1;
}

bool pcFatRemove(struct Pc* pc, int file) {
	unsigned drive;
	struct PcFat* f;
	struct PcFatFile const* const e = fileOf(pc, file, &drive, &f);
	if (!e || !drop(pc, drive, e->place)) {
		return false;
	}
	letGo(f, e->cluster);
	bool const good = keep(pc, drive, f);
	f->known = 0;
	return good;
}
