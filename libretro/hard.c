/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "hard.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { HEADS = 8, SECTORS = 17, HEADER = 4096 };

struct Hard {
	FILE *file, *over;               // over: what is written, or NULL when that goes to the file
	uint32_t from, count;            // where its first sector is, and how many there are
	unsigned cylinders, heads, sectors;
	uint8_t* has;                    // a bit for each sector that is in the second file
	uint32_t overFrom;
	bool dirty;
};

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
bool hardWrite(void* on, uint32_t number, const uint8_t* data) {
	struct Hard* const h = on;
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
void hardFlush(struct Hard* h) {
	if (h && h->dirty) {
		h->dirty = false;
		fflush(h->over ? h->over : h->file);
	}
}
