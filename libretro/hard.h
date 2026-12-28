/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQDOS_HARD_H
#define ARQDOS_HARD_H

// A hard disk as a file: the core's own in the save folder, which is made when it isn't there and written to, or an image of the player's, which
// is never changed: what is written over it goes to a second file.

#include <stdbool.h>
#include <stdint.h>

#define HARD_KINDS "hdi|nhd"

enum { HARD_SECTOR = 512 };
struct Hard;

// The disk in this file, of so many cylinders of 8 heads and 17 sectors when it has to be made. NULL when it can't be
struct Hard* hardOpen(const char* path, unsigned cylinders);
// Or an image, with a file for what is written
struct Hard* hardOpenOver(const char* image, const char* written);
void hardClose(struct Hard* h);
void hardShape(const struct Hard* h, unsigned* cylinders, unsigned* heads, unsigned* sectors);
bool hardRead(void* h, uint32_t number, uint8_t* data);
bool hardWrite(void* h, uint32_t number, const uint8_t* data);
void hardFlush(struct Hard* h);      // at a frame's end: what was written is in the file

#endif
