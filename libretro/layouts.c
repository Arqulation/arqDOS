/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "layouts.h"

#include "codes.h"

#include <string.h>

#include "layouts.inc"

static const char* nameOf(const char* path) {
	for (const char* c = path; *c; c++) {
		path = *c == '/' || *c == '\\' || *c == ':' ? c + 1 : path;
	}
	return path;
}
static char upper(char c) { return c >= 'a' && c <= 'z' ? (char) (c - 32) : c; }
static bool same(const char* a, const char* b) {
	for (; *a && upper(*a) == upper(*b); a++, b++) {}
	return upper(*a) == upper(*b);
}

// FNV-1a of the name in capitals, a 0 and the size (tools/layouts.py)
static uint64_t hashOf(const char* name, uint32_t size) {
	uint64_t hash = 0xcbf29ce484222325;
	do {
		hash = (hash ^ (uint8_t) upper(*name)) * 0x100000001b3;
	} while (*name++);
	for (unsigned n = 0; n < 4; n++) {
		hash = (hash ^ (size >> n * 8 & 0xff)) * 0x100000001b3;
	}
	return hash;
}

static int find(uint64_t hash) {
	size_t from = 0, to = sizeof(layoutFiles) / sizeof(*layoutFiles);
	while (from < to) {
		size_t const middle = (from + to) / 2;
		if (layoutFiles[middle].file == hash) {
			return layoutFiles[middle].layout;
		}
		*(layoutFiles[middle].file < hash ? &from : &to) = layoutFiles[middle].file < hash ? middle + 1 : middle;
	}
	return -1;
}

bool layoutFind(struct Layout* layout, const struct PcContent* content, const char* program) {
	*layout = (struct Layout) { 0 };
	int best = -1;
	for (unsigned n = 0; n < content->count; n++) {
		const char* const name = nameOf(content->name(content->from, n));
		size_t const length = strlen(name);
		int64_t const size = length && length <= 12 ? content->size(content->from, n) : -1;
		int const found = size >= 0 && size <= UINT32_MAX ? find(hashOf(name, (uint32_t) size)) : -1;
		if (found >= 0 && program && same(name, nameOf(program))) {
			best = found;
			break;
		}
		best = best < 0 ? found : best;
	}
	for (uint32_t n = best < 0 ? 0 : layoutStarts[best]; best >= 0 && n < layoutStarts[best + 1]; n++) {
		layout->binds[binds[layoutBinds[n]].control] = &binds[layoutBinds[n]];
	}
	return best >= 0;
}
