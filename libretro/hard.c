/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "hard.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

enum { HEADS = 8, SECTORS = 17, HEADER = 4096 };

struct Hard {
	FILE *file, *over;               // over: what is written, or NULL when that goes to the file
	uint32_t from, count;            // where its first sector is, and how many there are
	unsigned cylinders, heads, sectors;
	uint8_t* has;                    // a bit for each sector that is in the second file
	uint32_t overFrom;
	bool dirty;
	// The history: its writes are numbered from 1, each after another or 0, which is how the disk was at first
	FILE* past;
	uint8_t mark[8];                 // which history it is
	uint32_t at, writes, room;
	struct Write* list;
	char pastPath[4096];
};
struct Write { uint32_t after, sector, next, first; };   // (next: another after the same one; first: of those after this one)
enum { PAST_HEAD = 32, PAST_WRITE = 16 + 2 * HARD_SECTOR, PAST_MOST = 1 << 16 };

static uint32_t word(const uint8_t* p) { return p[0] | (uint32_t) p[1] << 8 | (uint32_t) p[2] << 16 | (uint32_t) p[3] << 24; }
static void put(uint8_t* p, uint32_t n) {
	for (unsigned i = 0; i < 4; i++) {
		p[i] = (uint8_t) (n >> 8 * i);
	}
}

// .hdi: eight words, the header's size, the disk's, a sector's, the sectors, heads and cylinders from the third on. .nhd: a name, a remark, and
// then the header's size, the cylinders, and in half words the heads, the sectors and a sector's size
static bool understand(struct Hard* h) {
	uint8_t head[512];
	uint32_t each;
	rewind(h->file);
	if (fread(head, sizeof(head), 1, h->file) != 1) {
		return false;
	}
	if (!memcmp(head, "T98HDDIMAGE.R0", 15)) {
		h->from = word(head + 272);
		h->cylinders = word(head + 276);
		h->heads = head[280] | head[281] << 8;
		h->sectors = head[282] | head[283] << 8;
		each = head[284] | (uint32_t) head[285] << 8;
	} else {
		h->from = word(head + 8);
		each = word(head + 16);
		h->sectors = word(head + 20);
		h->heads = word(head + 24);
		h->cylinders = word(head + 28);
	}
	// (Of the older ones with 256 bytes to a sector none can be on this connector)
	if (each != HARD_SECTOR || !h->cylinders || h->cylinders > 65535 || !h->heads || h->heads > 16 || !h->sectors || h->sectors > 255 || h->from < 32 || h->from > 1 << 20) {
		return false;
	}
	h->count = h->cylinders * h->heads * h->sectors;
	return true;
}

static struct Hard* start(const char* path, const char* how) {
	struct Hard* const h = calloc(1, sizeof(*h));
	if (h) {
		h->file = fopen(path, how);
	}
	return h;
}

struct Hard* hardOpen(const char* path, unsigned cylinders) {
	struct Hard* h = start(path, "r+b");
	if (h && !h->file) {
		free(h);
		h = start(path, "w+bx");     // (never over one that is there and can't be written to)
		uint8_t head[HEADER] = { 0 };
		uint32_t const size = cylinders * HEADS * SECTORS * HARD_SECTOR;
		put(head + 8, HEADER);
		put(head + 12, size);
		put(head + 16, HARD_SECTOR);
		put(head + 20, SECTORS);
		put(head + 24, HEADS);
		put(head + 28, cylinders);
		// (Its last byte is enough for its size: the host needn't give it room before there's something in it)
		if (h && h->file && (fwrite(head, HEADER, 1, h->file) != 1 || fseek(h->file, (long) (HEADER + size - 1), SEEK_SET) || fputc(0, h->file) || fflush(h->file))) {
			fclose(h->file);
			h->file = NULL;
			remove(path);
		}
	}
	if (h && (!h->file || !understand(h))) {
		hardClose(h);
		return NULL;
	}
	return h;
}

static const uint8_t overMagic[8] = "ARQHARD";
struct Hard* hardOpenOver(const char* image, const char* written) {
	struct Hard* const h = start(image, "rb");
	if (!h || !h->file || !understand(h)) {
		hardClose(h);
		return NULL;
	}
	uint32_t const bits = (h->count + 7) / 8;
	h->overFrom = (16 + bits + 4095) & ~4095u;
	h->has = calloc(1, bits);
	h->over = h->has ? fopen(written, "r+b") : NULL;
	uint8_t head[16];
	if (h->over) {
		if (fread(head, 16, 1, h->over) != 1 || memcmp(head, overMagic, 8) || word(head + 8) != h->count || fread(h->has, bits, 1, h->over) != 1) {
			hardClose(h);            // (another disk's: it isn't written over)
			return NULL;
		}
	} else if (h->has) {
		h->over = fopen(written, "w+bx");
		memcpy(head, overMagic, 8);
		put(head + 8, h->count);
		put(head + 12, 0);
		if (h->over && (fwrite(head, 16, 1, h->over) != 1 || fwrite(h->has, bits, 1, h->over) != 1 || fflush(h->over))) {
			fclose(h->over);
			h->over = NULL;
			remove(written);
		}
	}
	if (!h->over) {
		hardClose(h);
		return NULL;
	}
	return h;
}

void hardClose(struct Hard* h) {
	if (h) {
		if (h->file) {
			fclose(h->file);
		}
		if (h->over) {
			fclose(h->over);
		}
		if (h->past) {
			fclose(h->past);
		}
		free(h->list);
		free(h->has);
		free(h);
	}
}
void hardShape(const struct Hard* h, unsigned* cylinders, unsigned* heads, unsigned* sectors) {
	*cylinders = h->cylinders;
	*heads = h->heads;
	*sectors = h->sectors;
}
bool hardRead(void* on, uint32_t number, uint8_t* data) {
	struct Hard* const h = on;
	bool const second = h->over && h->has[number >> 3] >> (number & 7) & 1;
	FILE* const f = second ? h->over : h->file;
	if (number >= h->count || fseek(f, (long) ((second ? h->overFrom : h->from) + number * HARD_SECTOR), SEEK_SET)) {
		return false;
	}
	// (An image can be shorter than it says: the rest is empty)
	size_t const got = fread(data, 1, HARD_SECTOR, f);
	memset(data + got, 0, HARD_SECTOR - got);
	return !ferror(f);
}
static bool store(struct Hard* h, uint32_t number, const uint8_t* data) {
	FILE* const f = h->over ? h->over : h->file;
	if (number >= h->count || fseek(f, (long) ((h->over ? h->overFrom : h->from) + number * HARD_SECTOR), SEEK_SET) || fwrite(data, HARD_SECTOR, 1, f) != 1) {
		return false;
	}
	h->dirty = true;
	if (h->over && !(h->has[number >> 3] >> (number & 7) & 1)) {
		h->has[number >> 3] |= (uint8_t) (1u << (number & 7));
		return !fseek(f, (long) (16 + (number >> 3)), SEEK_SET) && fputc(h->has[number >> 3], f) != EOF;
	}
	return true;
}
static void pastHead(struct Hard* h);
void hardFlush(struct Hard* h) {
	if (h && h->dirty) {
		h->dirty = false;
		fflush(h->over ? h->over : h->file);
		pastHead(h);
	}
}

// --- The history

static void pastForget(struct Hard* h) {
	if (h->past) {
		fclose(h->past);
	}
	free(h->list);
	h->past = NULL;
	h->list = NULL;
	h->at = h->writes = h->room = 0;
}
static void pastHead(struct Hard* h) {
	uint8_t head[PAST_HEAD] = "ARQPAST";
	memcpy(head + 8, h->mark, 8);
	put(head + 16, h->count);
	put(head + 20, h->at);
	if (h->past && (fseek(h->past, 0, SEEK_SET) || fwrite(head, sizeof(head), 1, h->past) != 1 || fflush(h->past))) {
		pastForget(h);
	}
}
// One write's before (0) or after (1)
static bool pastData(struct Hard* h, uint32_t n, unsigned after, uint8_t data[HARD_SECTOR]) {
	return !fseek(h->past, (long) (PAST_HEAD + (n - 1) * PAST_WRITE + 16 + after * HARD_SECTOR), SEEK_SET) && fread(data, HARD_SECTOR, 1, h->past) == 1;
}
static bool pastAdd(struct Hard* h, uint32_t after, uint32_t sector) {
	if (h->writes + 1 >= h->room) {
		uint32_t const room = h->room ? h->room * 2 : 1024;
		struct Write* const list = realloc(h->list, room * sizeof(*list));
		if (!list) {
			return false;
		}
		memset(list + h->room, 0, (room - h->room) * sizeof(*list));
		h->list = list;
		h->room = room;
	}
	h->list[++h->writes] = (struct Write) { after, sector, h->list[after].first, 0 };
	h->list[after].first = h->writes;
	return true;
}
// Whether the file is this disk's as it is now: it may have been changed elsewhere, or the last run been cut short
static bool pastFits(struct Hard* h) {
	uint8_t head[PAST_HEAD], one[16], data[HARD_SECTOR], now[HARD_SECTOR];
	if (fread(head, sizeof(head), 1, h->past) != 1 || memcmp(head, "ARQPAST", 8) || word(head + 16) != h->count || !pastAdd(h, 0, 0)) {
		return false;
	}
	h->writes = 0;
	h->list[0].first = 0;
	memcpy(h->mark, head + 8, 8);
	h->at = word(head + 20);
	while (h->writes < PAST_MOST && !fseek(h->past, (long) (PAST_HEAD + h->writes * PAST_WRITE), SEEK_SET) && fread(one, sizeof(one), 1, h->past) == 1) {
		if (word(one) > h->writes || word(one + 4) >= h->count || !pastAdd(h, word(one), word(one + 4))) {
			return false;
		}
	}
	if (h->at > h->writes || (h->writes && !pastData(h, h->writes, 1, data))) {
		return false;
	}
	uint32_t seen[64];
	unsigned count = 0;
	for (uint32_t n = h->at; n && count < 64; n = h->list[n].after) {
		bool again = false;
		for (unsigned k = 0; k < count; k++) {
			again |= seen[k] == h->list[n].sector;
		}
		seen[count++] = h->list[n].sector;
		if (!again && (!pastData(h, n, 1, data) || !hardRead(h, h->list[n].sector, now) || memcmp(data, now, sizeof(now)))) {
			return false;
		}
	}
	return true;
}
static void pastStart(struct Hard* h, const char* path) {
	pastForget(h);
	h->past = fopen(path, "w+b");
	static uint32_t counted;
	uint64_t const mark = ((uint64_t) time(NULL) << 24 ^ (uint64_t) clock() << 8 ^ ++counted) | 1;
	put(h->mark, (uint32_t) mark);
	put(h->mark + 4, (uint32_t) (mark >> 32));
	if (h->past && !pastAdd(h, 0, 0)) {
		pastForget(h);
	}
	h->writes = 0;
	if (h->past) {
		h->list[0].first = 0;
	}
	pastHead(h);
}
void hardHistory(struct Hard* h, const char* path) {
	pastForget(h);
	snprintf(h->pastPath, sizeof(h->pastPath), "%s", path);
	h->past = fopen(path, "r+b");
	if (!h->past || !pastFits(h)) {
		pastStart(h, path);
	}
}
void hardPlace(const struct Hard* h, uint8_t out[HARD_PLACE]) {
	memset(out, 0, HARD_PLACE);
	if (h && h->past) {
		memcpy(out, h->mark, 8);
		put(out + 8, h->at);
	}
}
bool hardGo(struct Hard* h, const uint8_t in[HARD_PLACE]) {
	uint32_t from = h ? h->at : 0, to = word(in + 8);
	if (!h || !h->past || memcmp(in, h->mark, 8) || to > h->writes) {
		return false;
	}
	if (from == to) {
		return true;
	}
	// Back to where the two ways part, and from there on to the other
	uint32_t* const way = malloc((h->writes + 1) * sizeof(*way));
	uint8_t data[HARD_SECTOR];
	unsigned steps = 0;
	bool good = way != NULL;
	while (good && from != to) {
		if (from > to) {
			good = pastData(h, from, 0, data) && store(h, h->list[from].sector, data);
			from = h->list[from].after;
			h->at = from;
		} else {
			way[steps++] = to;
			to = h->list[to].after;
		}
	}
	while (good && steps) {
		uint32_t const n = way[--steps];
		good = pastData(h, n, 1, data) && store(h, h->list[n].sector, data);
		h->at = n;
	}
	free(way);
	hardFlush(h);
	return good;
}

bool hardWrite(void* on, uint32_t number, const uint8_t* data) {
	struct Hard* const h = on;
	uint8_t was[HARD_SECTOR], other[HARD_SECTOR];
	if (!h->past || number >= h->count || !hardRead(h, number, was)) {
		return store(h, number, data);
	}
	if (!memcmp(was, data, HARD_SECTOR)) {
		return true;
	}
	// (After going back the same is often written again)
	for (uint32_t n = h->list[h->at].first; n; n = h->list[n].next) {
		if (h->list[n].sector == number && pastData(h, n, 1, other) && !memcmp(other, data, HARD_SECTOR)) {
			h->at = n;
			return store(h, number, data);
		}
	}
	if (h->writes == PAST_MOST) {
		pastStart(h, h->pastPath);
	}
	uint8_t head[16] = { 0 };
	put(head, h->at);
	put(head + 4, number);
	if (h->past && (fseek(h->past, (long) (PAST_HEAD + h->writes * PAST_WRITE), SEEK_SET) || fwrite(head, sizeof(head), 1, h->past) != 1 ||
			fwrite(was, HARD_SECTOR, 1, h->past) != 1 || fwrite(data, HARD_SECTOR, 1, h->past) != 1 || !pastAdd(h, h->at, number))) {
		pastForget(h);
	}
	h->at = h->past ? h->writes : 0;
	return store(h, number, data);
}
