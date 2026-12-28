/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// diskfiletest: the hard disk's file is made, kept and never written over by another, and an image stays as it is under what is written.

#include "hard.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned checks, wrong;
static void is(const char* what, unsigned got, unsigned want) {
	checks++;
	if (got != want) {
		wrong++;
		printf("%s: %u, not %u\n", what, got, want);
	}
}
static uint32_t sumOf(const char* path) {
	FILE* const f = fopen(path, "rb");
	uint32_t sum = 2166136261;
	for (int c; f && (c = fgetc(f)) != EOF;) {
		sum = (sum ^ (unsigned) c) * 16777619;
	}
	if (f) {
		fclose(f);
	}
	return sum;
}

int main(void) {
	static const char own[] = "diskfiletest.hdi", over[] = "diskfiletest.written";
	remove(own);
	remove(over);
	uint8_t data[HARD_SECTOR], back[HARD_SECTOR];
	struct Hard* h = hardOpen(own, 10);
	is("it is made", h != NULL, 1);
	if (!h) {
		return 1;
	}
	unsigned c, n, s;
	hardShape(h, &c, &n, &s);
	is("with its shape", c * 10000 + n * 100 + s, 10 * 10000 + 817);
	is("it is empty", hardRead(h, 1359, back) && !back[0] && !back[511], 1);
	is("and no longer than that", hardRead(h, 1360, back), 0);
	memset(data, 0x5a, sizeof(data));
	is("a sector is written", hardWrite(h, 1359, data), 1);
	is("but not past the end", hardWrite(h, 1360, data), 0);
	hardClose(h);
	h = hardOpen(own, 99);
	hardShape(h, &c, &n, &s);
	is("it is the same one again", c, 10);
	is("with what was written", hardRead(h, 1359, back) && !memcmp(back, data, sizeof(data)), 1);
	hardClose(h);
	uint32_t const sum = sumOf(own);
	h = hardOpenOver(own, over);
	is("an image opens", h != NULL, 1);
	is("with what is in it", hardRead(h, 1359, back) && back[0] == 0x5a, 1);
	memset(data, 0xa5, sizeof(data));
	is("it can be written over", hardWrite(h, 1359, data) && hardWrite(h, 0, data), 1);
	hardClose(h);
	h = hardOpenOver(own, over);
	is("which stays", h && hardRead(h, 1359, back) && back[0] == 0xa5 && hardRead(h, 0, back) && back[511] == 0xa5 && hardRead(h, 1, back) && !back[0], 1);
	hardClose(h);
	is("and leaves the image alone", sumOf(own), sum);
	remove(own);
	h = hardOpen(own, 11);
	hardClose(h);
	is("another disk doesn't get what was written over this one", hardOpenOver(own, over) == NULL, 1);
	is("nor is a file that isn't a disk one", hardOpen(over, 10) == NULL, 1);
	remove(own);
	remove(over);
	printf("%u checks, %u wrong\n", checks, wrong);
	return wrong != 0;
}
