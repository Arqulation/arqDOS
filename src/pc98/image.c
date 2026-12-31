/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
// The kinds of disk images that only the PC-98's emulators have, made into a .d88, which has all that they say: .fdi (a header, then the
// sectors), .hdm and the like (the sectors alone), .fdd (a table of 26 sectors for each track, some only a byte they are full of) and .nfd
// (a table of the sectors, with how each was read; its second kind has several readings of one, of which the first is taken).
#include "pc98.h"
#include <stdlib.h>
#include <string.h>

enum { TRACKS = 164, TABLE = 0x20, FIRST = 0x2b0, HEADER = 16, DOUBLE_MOST = 6250, STATUS_DELETED = 0x10 };

struct Making { uint8_t* out; size_t size, room, track; unsigned most; bool failed, high; };

static unsigned get16(const uint8_t* p) { return p[0] | (unsigned) p[1] << 8; }
static uint32_t get32(const uint8_t* p) { return get16(p) | (uint32_t) get16(p + 2) << 16; }
static void put16(uint8_t* p, unsigned n) {
	p[0] = (uint8_t) n;
	p[1] = (uint8_t) (n >> 8);
}
static void put32(uint8_t* p, uint32_t n) {
	put16(p, n & 0xffff);
	put16(p + 2, n >> 16);
}

static void begin(struct Making* m, unsigned track) {
	m->track = m->size;
	put32(m->out + TABLE + 4 * track, (uint32_t) m->size);
}
// A sector of the track begun last, a copy of data, or full of one byte when that is NULL
static void sector(struct Making* m, const uint8_t id[4], bool single, bool deleted, uint8_t status, const uint8_t* data, uint8_t full) {
	size_t const size = (size_t) 128 << (id[3] & 7);
	if (m->failed || id[3] > 6 || m->size + HEADER + size > m->room) {
		m->failed = true;
		return;
	}
	uint8_t* const to = m->out + m->size;
	memcpy(to, id, 4);
	to[6] = single ? 0x40 : 0;
	to[7] = deleted ? STATUS_DELETED : 0;
	to[8] = status;
	put16(to + 14, (unsigned) size);
	if (data) {
		memcpy(to + HEADER, data, size);
	} else {
		memset(to + HEADER, full, size);
	}
	m->size += HEADER + size;
	unsigned count = 0, bytes = 0;
	for (size_t at = m->track; at < m->size; at += HEADER + get16(m->out + at + 14)) {
		count++;
		bytes += get16(m->out + at + 14);
	}
	for (size_t at = m->track; at < m->size; at += HEADER + get16(m->out + at + 14)) {
		put16(m->out + at + 4, count);
	}
	m->most = bytes > m->most ? bytes : m->most;
}

// Sectors alone, all of one size. A disk of 26 to a track can have the first in single density, with half as many bytes
static bool plain(struct Making* m, const uint8_t* data, size_t size, unsigned bytes, unsigned sectors, unsigned heads, unsigned cylinders) {
	unsigned code = 0;
	while (code < 6 && 128u << code != bytes) {
		code++;
	}
	size_t const whole = (size_t) bytes * sectors * heads * cylinders;
	bool const single = sectors == 26 && bytes == 256 && size + 26 * 128 == whole;
	if (code == 6 || !sectors || sectors > 128 || !heads || heads > 2 || !cylinders || cylinders > TRACKS / 2 || (size < whole && !single)) {
		return false;
	}
	for (unsigned t = 0; t < cylinders * heads; t++) {
		bool const isSingle = single && !t;
		begin(m, t / heads * 2 + t % heads);
		for (unsigned s = 1; s <= sectors; s++) {
			uint8_t const id[4] = { (uint8_t) (t / heads), (uint8_t) (t % heads), (uint8_t) s, isSingle ? 0 : (uint8_t) code };
			sector(m, id, isSingle, false, 0, data, 0);
			data += isSingle ? 128 : bytes;
		}
	}
	return true;
}

static bool fdd(struct Making* m, const uint8_t* data, size_t size) {
	enum { MAP = 0xdc, SECTORS = 26, ALL = 160 };
	if (size < MAP + 12 * SECTORS * ALL) {
		return false;
	}
	for (unsigned t = 0; t < ALL; t++) {
		bool begun = false;
		for (unsigned s = 0; s < SECTORS; s++) {
			const uint8_t* const e = data + MAP + 12 * (SECTORS * t + s);
			uint32_t const at = get32(e + 8);
			if (e[0] == 0xff || e[3] > 6) {
				continue;
			}
			if (at != UINT32_MAX && (at > size || size - at < (size_t) 128 << e[3])) {
				return false;
			}
			if (!begun) {
				begin(m, t);
				begun = true;
			}
			sector(m, e, !e[6], e[5], 0, at == UINT32_MAX ? NULL : data + at, e[4]);
		}
	}
	return true;
}

static bool nfd(struct Making* m, const uint8_t* data, size_t size) {
	enum { SIZE = 0x110, MAP = 0x120, SECTORS = 26, ALL = 163 };
	bool const second = data[13] == '1';
	size_t at = size >= MAP ? get32(data + SIZE) : size;
	if (at < MAP + (second ? 4 * TRACKS : 16 * SECTORS * ALL) || at > size) {
		return false;
	}
	size_t const tables = at;
	for (unsigned t = 0; t < (second ? TRACKS : ALL); t++) {
		size_t const own = second ? get32(data + MAP + 4 * t) : MAP + 16 * SECTORS * t;
		if (!own) {
			continue;
		}
		if (own + 16 > tables) {
			return false;
		}
		unsigned const count = second ? get16(data + own) : SECTORS, tests = second ? get16(data + own + 2) : 0;
		const uint8_t* e = data + own + (second ? 16 : 0);
		if ((size_t) (e - data) + 16 * ((size_t) count + tests) > tables) {
			return false;
		}
		bool begun = false;
		for (unsigned s = 0; s < count; s++, e += 16) {
			if (e[0] == 0xff && !second) {
				continue;
			}
			size_t const bytes = (size_t) 128 << (e[3] & 7), all = bytes * (second ? e[10] + 1u : 1);
			if (e[3] > 6 || all > size - at) {
				return false;
			}
			if (!begun) {
				begin(m, t);
				begun = true;
			}
			sector(m, e, !e[4], e[5], e[6], data + at, 0);
			m->high |= !second && e[10] == 0x90;
			at += all;
		}
		// (What reading a whole track gave has no place in a .d88)
		for (unsigned s = 0; s < tests; s++, e += 16) {
			size_t const all = (size_t) get32(e + 10) * (e[9] + 1u);
			if (all > size - at) {
				return false;
			}
			at += all;
		}
	}
	return true;
}

static bool any(struct Making* m, const uint8_t* data, size_t size) {
	static struct { uint32_t size; uint16_t bytes; uint8_t sectors, cylinders; } const plains[] = {
		{ 1474560, 512, 18, 80 }, { 1261568, 1024, 8, 77 }, { 1228800, 512, 15, 80 }, { 1025024, 256, 26, 77 }, { 1021696, 256, 26, 77 }, { 737280, 512, 9, 80 }, { 655360, 512, 8, 80 },
	};
	if (size > 16 && !memcmp(data, "VFD1.00", 7)) {
		return fdd(m, data, size);
	}
	if (size > 16 && !memcmp(data, "T98FDDIMAGE.R", 13)) {
		return nfd(m, data, size);
	}
	for (unsigned n = 0; n < sizeof(plains) / sizeof(plains[0]); n++) {
		if (size == plains[n].size) {
			return plain(m, data, size, plains[n].bytes, plains[n].sectors, 2, plains[n].cylinders);
		}
	}
	if (size > 4096 && !get32(data) && get32(data + 8) >= 32 && get32(data + 8) < size && get32(data + 12) == size - get32(data + 8)) {
		uint32_t const from = get32(data + 8);
		return plain(m, data + from, size - from, get32(data + 16), get32(data + 20), get32(data + 24), get32(data + 28));
	}
	return false;
}

uint8_t* pc98Image(const uint8_t* data, size_t size, size_t* made) {
	struct Making m = { .size = FIRST, .room = FIRST + 4 * size + ((size_t) 2 << 20) };
	m.out = calloc(1, m.room);
	if (!m.out || !any(&m, data, size) || m.failed || m.size == FIRST) {
		free(m.out);
		return NULL;
	}
	m.out[0x1b] = m.high || m.most > DOUBLE_MOST ? 0x20 : 0x10;   // (which of the two densities isn't always said, but only one has so much on a track)
	put32(m.out + 0x1c, (uint32_t) m.size);
	*made = m.size;
	return m.out;
}
