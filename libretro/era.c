/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
// A game doesn't say which processor it is for. Its year does, as far as anything can: early games are timed for the 8088, and later ones
// need more. The dates of the files inside don't help, as archives are often packed again with one date for all. What can be seen in
// the programs is a DOS extender, which needs an 80386.

#include "era.h"

#include "pc/pc.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

static int yearIn(const char* from, const char* end) {
	for (; end - from >= 6; from++) {
		if (*from != '(' || !isdigit((unsigned char) from[1]) || !isdigit((unsigned char) from[2]) || !isdigit((unsigned char) from[3]) ||
			!isdigit((unsigned char) from[4]) || isdigit((unsigned char) from[5])) {
			continue;
		}
		int const year = atoi(from + 1);
		if (year >= 1975 && year <= 2099) {
			return year;
		}
	}
	return 0;
}

int eraYear(const char* path) {
	if (!path) {
		return 0;
	}
	const char* end = path + strlen(path);
	for (int part = 0; part < 2 && end > path; part++) {
		const char* start = end;
		while (start > path && start[-1] != '/' && start[-1] != '\\') {
			start--;
		}
		int const year = yearIn(start, end);
		if (year) {
			return year;
		}
		end = start > path ? start - 1 : path;
	}
	return 0;
}

static bool endsIn(const char* name, const char* with) {
	size_t const length = strlen(name), its = strlen(with);
	if (length < its) {
		return false;
	}
	for (size_t n = 0; n < its; n++) {
		if (toupper((unsigned char) name[length - its + n]) != with[n]) {
			return false;
		}
	}
	return true;
}

static bool marked(const uint8_t* data, uint32_t size) {
	static const char* const marks[] = { "DOS/4G", "PMODE/W", "CauseWay", "CWSDPMI", "go32stub", "386|DOS", "32RTM" };
	for (uint32_t at = 0; at < size; at++) {
		for (unsigned n = 0; n < sizeof(marks) / sizeof(*marks); n++) {
			if (data[at] == (uint8_t) marks[n][0] && at + strlen(marks[n]) <= size && !memcmp(data + at, marks[n], strlen(marks[n]))) {
				return true;
			}
		}
	}
	return false;
}

bool eraExtended(const struct PcContent* content) {
	enum { LOOKED_AT = 3, MOST = 3 << 20 };
	unsigned largest[LOOKED_AT];
	int64_t sizes[LOOKED_AT] = { 0 };
	for (unsigned n = 0; n < content->count; n++) {
		const char* const name = content->name(content->from, n);
		if (!name || (!endsIn(name, ".EXE") && !endsIn(name, ".COM"))) {
			continue;
		}
		if (endsIn(name, "DOS4GW.EXE") || endsIn(name, "CWSDPMI.EXE")) {
			return true;
		}
		int64_t const size = content->size(content->from, n);
		for (unsigned k = 0; k < LOOKED_AT && size <= MOST; k++) {
			if (size > sizes[k]) {
				memmove(largest + k + 1, largest + k, (LOOKED_AT - 1 - k) * sizeof(*largest));
				memmove(sizes + k + 1, sizes + k, (LOOKED_AT - 1 - k) * sizeof(*sizes));
				largest[k] = n;
				sizes[k] = size;
				break;
			}
		}
	}
	bool found = false;
	for (unsigned k = 0; k < LOOKED_AT && sizes[k] && !found; k++) {
		uint8_t* const data = malloc((size_t) sizes[k]);
		found = data && content->read(content->from, largest[k], 0, data, (uint32_t) sizes[k]) && marked(data, (uint32_t) sizes[k]);
		free(data);
	}
	return found;
}

uint8_t eraProcessor(const char* path, const struct PcContent* content) {
	int const year = eraYear(path);
	if (year >= 1992) {
		return year >= 1996 ? PC_80486DX4 : PC_80486DX2;
	}
	bool const extended = eraExtended(content);
	if (!year) {
		return extended ? PC_80486DX2 : PC_80386;
	}
	return year >= 1989 || extended ? PC_80386 : year >= 1987 ? PC_80286 : PC_8088;
}
