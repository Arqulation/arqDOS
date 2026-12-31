/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "packs.h"
#include "files.h"

#include <7z.h>
#include <7zCrc.h>
#include <7zFile.h>
#include <inplace.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <unpack.h>

enum { LOOK = 1 << 18, SPARE = 64 << 20 };

struct Entry {
	char* name;
	uint32_t file;                    // its number in the .7z, where folders are counted too
	const uint8_t* data;              // once its block is unpacked
	struct InPlaceFile* member;       // or a .zip's
	FILE* elsewhere;
};
struct Block { Byte* data; size_t size; uint32_t index; };
struct Source { ISeekInStream calls; FILE* f; };
struct Pack {
	struct InPlace* zip;
	struct Source source;
	CLookToRead2 look;
	CSzArEx db;
	struct Block* blocks;
	struct Entry* entries;
	unsigned count;
	char* folder;
	FILE* (*open)(const char* path);
};

static void* give(ISzAllocPtr p, size_t size) { return (void) p, size ? malloc(size) : NULL; }
static void take(ISzAllocPtr p, void* address) { (void) p, free(address); }
static const ISzAlloc memory = { give, take };

static SRes sourceRead(const ISeekInStream* p, void* to, size_t* size) {
	FILE* const f = ((const struct Source*) p)->f;
	*size = fread(to, 1, *size, f);
	return ferror(f) ? SZ_ERROR_READ : SZ_OK;
}
static SRes sourceSeek(const ISeekInStream* p, int64_t* at, ESzSeek from) {
	FILE* const f = ((const struct Source*) p)->f;
	if (fseeko(f, (off_t) *at, from == SZ_SEEK_SET ? SEEK_SET : from == SZ_SEEK_CUR ? SEEK_CUR : SEEK_END)) {
		return SZ_ERROR_READ;
	}
	*at = ftello(f);
	return SZ_OK;
}

// (The frontend's own way to files is for paths that this can't open)
static FILE* openFile(const char* path) {
	FILE* const f = fopen(path, "rb");
	return f ? f : arqVfsOpen(path);
}

bool packIs(const char* path) { return arqHasExtension(path, "zip") || arqHasExtension(path, "7z"); }

// UTF-16 to UTF-8, with every separator a /
static char* nameOf(const CSzArEx* db, uint32_t file) {
	size_t const units = SzArEx_GetFileNameUtf16(db, file, NULL);
	uint16_t* const wide = malloc((units + 1) * sizeof(*wide));
	char* const name = malloc(units * 3 + 1);
	if (!wide || !name) {
		free(wide);
		free(name);
		return NULL;
	}
	SzArEx_GetFileNameUtf16(db, file, wide);
	wide[units] = 0;
	char* to = name;
	for (size_t n = 0; n < units && wide[n]; n++) {
		uint32_t c = wide[n];
		if (c >= 0xd800 && c < 0xdc00 && wide[n + 1] >= 0xdc00 && wide[n + 1] < 0xe000) {
			c = 0x10000 + ((c - 0xd800) << 10) + (wide[++n] - 0xdc00u);
			*to++ = (char) (0xf0 | c >> 18);
			*to++ = (char) (0x80 | (c >> 12 & 0x3f));
			*to++ = (char) (0x80 | (c >> 6 & 0x3f));
			*to++ = (char) (0x80 | (c & 0x3f));
		} else if (c >= 0x800) {
			*to++ = (char) (0xe0 | c >> 12);
			*to++ = (char) (0x80 | (c >> 6 & 0x3f));
			*to++ = (char) (0x80 | (c & 0x3f));
		} else if (c >= 0x80) {
			*to++ = (char) (0xc0 | c >> 6);
			*to++ = (char) (0x80 | (c & 0x3f));
		} else {
			*to++ = c == '\\' ? '/' : (char) c;
		}
	}
	*to = 0;
	free(wide);
	return name;
}

static bool openSeven(struct Pack* p, const char* path) {
	static bool ready;
	if (!ready) {
		CrcGenerateTable();
		ready = true;
	}
	p->source.f = openFile(path);
	p->look.buf = malloc(LOOK);
	if (!p->source.f || !p->look.buf) {
		return false;
	}
	p->source.calls.Read = sourceRead;
	p->source.calls.Seek = sourceSeek;
	LookToRead2_CreateVTable(&p->look, False);
	p->look.bufSize = LOOK;
	p->look.realStream = &p->source.calls;
	LookToRead2_Init(&p->look);
	if (SzArEx_Open(&p->db, &p->look.vt, &memory, &memory) != SZ_OK) {
		return false;
	}
	p->entries = calloc(p->db.NumFiles + 1u, sizeof(*p->entries));
	p->blocks = calloc(p->db.db.NumFolders + 1u, sizeof(*p->blocks));
	if (!p->entries || !p->blocks) {
		return false;
	}
	for (uint32_t n = 0; n < p->db.db.NumFolders; n++) {
		p->blocks[n].index = UINT32_MAX;
	}
	for (uint32_t n = 0; n < p->db.NumFiles; n++) {
		if (!SzArEx_IsDir(&p->db, n)) {
			struct Entry* const e = &p->entries[p->count];
			e->file = n;
			e->name = nameOf(&p->db, n);
			if (!e->name) {
				return false;
			}
			p->count++;
		}
	}
	return true;
}

struct Pack* packOpen(const char* path, char* error, size_t errorSize) {
	struct Pack* const p = calloc(1, sizeof(*p));
	if (!p) {
		snprintf(error, errorSize, "There isn't enough memory");
		return NULL;
	}
	SzArEx_Init(&p->db);
	bool good;
	if (arqHasExtension(path, "7z")) {
		good = openSeven(p, path);
	} else {
		p->zip = inPlaceOpen(path);
		p->count = p->zip ? (unsigned) inPlaceCount(p->zip) : 0;
		p->entries = calloc(p->count + 1u, sizeof(*p->entries));
		good = p->zip && p->entries;
	}
	if (!good) {
		snprintf(error, errorSize, "The archive can't be read: it's damaged, or of a kind that isn't known");
		packClose(p);
		return NULL;
	}
	return p;
}

unsigned packCount(const struct Pack* p) { return p->count; }
const char* packName(struct Pack* p, unsigned n) { return p->zip ? inPlaceName(p->zip, (int) n) : p->entries[n].name; }

static struct InPlaceFile* member(struct Pack* p, unsigned n) {
	if (!p->entries[n].member) {
		p->entries[n].member = inPlaceMember(p->zip, (int) n);
	}
	return p->entries[n].member;
}

int64_t packSize(struct Pack* p, unsigned n) {
	if (p->zip) {
		struct InPlaceFile* const f = member(p, n);
		return f ? inPlaceFileSize(f) : -1;
	}
	return (int64_t) SzArEx_GetFileSize(&p->db, p->entries[n].file);
}

static bool readElsewhere(struct Pack* p, struct Entry* e, uint64_t at, void* to, size_t size) {
	if (!e->elsewhere) {
		size_t const room = strlen(p->folder) + strlen(e->name) + 1;
		char* const path = malloc(room);
		if (path) {
			snprintf(path, room, "%s%s", p->folder, e->name);
			e->elsewhere = p->open(path);
			if (!e->elsewhere) {
				e->elsewhere = openFile(path);
			}
			free(path);
		}
	}
	return e->elsewhere && !fseeko(e->elsewhere, (off_t) at, SEEK_SET) && fread(to, 1, size, e->elsewhere) == size;
}

bool packRead(struct Pack* p, unsigned n, uint64_t at, void* to, size_t size) {
	struct Entry* const e = &p->entries[n];
	int64_t const whole = packSize(p, n);
	if (whole < 0 || at > (uint64_t) whole || size > (uint64_t) whole - at) {
		return false;
	}
	if (!size) {
		return true;
	}
	if (p->zip) {
		return inPlaceFileRead(e->member, (int64_t) at, to, size);
	}
	if (p->folder) {
		return readElsewhere(p, e, at, to, size);
	}
	if (!e->data) {
		uint32_t const block = p->db.FileToFolder[e->file];
		if (block == UINT32_MAX) {
			return false;
		}
		struct Block* const b = &p->blocks[block];
		size_t from = 0, length = 0;
		if (SzArEx_Extract(&p->db, &p->look.vt, e->file, &b->index, &b->data, &b->size, &from, &length, &memory, &memory) != SZ_OK || length != (size_t) whole) {
			return false;
		}
		e->data = b->data + from;
	}
	memcpy(to, e->data + at, size);
	return true;
}

bool packReady(struct Pack* p, char* error, size_t errorSize) {
	if (p->zip || p->folder) {
		return true;
	}
	uint64_t whole = SPARE;
	for (uint32_t n = 0; n < p->db.db.NumFolders; n++) {
		whole += p->blocks[n].data ? 0 : SzAr_GetFolderUnpackSize(&p->db.db, n);
	}
	uint64_t const available = unpackMemoryAvailable();
	if (available && whole > available) {
		snprintf(error, errorSize, "The .7z needs %u MB of memory and %u MB are free: a .zip needs none", (unsigned) (whole >> 20), (unsigned) (available >> 20));
		return false;
	}
	for (unsigned n = 0; n < p->count; n++) {
		uint8_t first;
		if (packSize(p, n) > 0 && !packRead(p, n, 0, &first, 1)) {
			snprintf(error, errorSize, "The .7z can't be unpacked: it's damaged, or of a kind of compression that isn't known (%s)", p->entries[n].name);
			return false;
		}
	}
	return true;
}

void packElsewhere(struct Pack* p, const char* folder, FILE* (*open)(const char* path)) {
	if (!p->zip) {
		p->folder = strdup(folder);
		p->open = open;
	}
}

void packClose(struct Pack* p) {
	for (unsigned n = 0; n < p->count && p->entries; n++) {
		free(p->entries[n].name);
		if (p->entries[n].elsewhere) {
			fclose(p->entries[n].elsewhere);
		}
	}
	if (p->zip) {
		inPlaceClose(p->zip);
	} else {
		for (uint32_t n = 0; n < p->db.db.NumFolders && p->blocks; n++) {
			free(p->blocks[n].data);
		}
		SzArEx_Free(&p->db, &memory);
		free(p->look.buf);
		if (p->source.f) {
			fclose(p->source.f);
		}
	}
	free(p->blocks);
	free(p->entries);
	free(p->folder);
	free(p);
}
