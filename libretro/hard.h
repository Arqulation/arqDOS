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

// Every write, with what was there before, in a third file: a save state has the disk's place in it, and the disk goes back there with the state,
// or forward again. (Without the file, or once it's full and starts anew, states from before leave the disk as it is.)
enum { HARD_PLACE = 16 };
void hardHistory(struct Hard* h, const char* path);
void hardPlace(const struct Hard* h, uint8_t out[HARD_PLACE]);      // all 0 without a history
bool hardGo(struct Hard* h, const uint8_t in[HARD_PLACE]);          // false: that isn't in it

#endif
